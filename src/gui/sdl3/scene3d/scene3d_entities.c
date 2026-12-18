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
 *Name:          Scene3D Entities
 *Filename:      scene3d_entities.c
 *Purpose:
 *  Turns the overview snapshot's tank, builder and shell
 *  lists into placements, and adds what the lists do not
 *  name. scene3d_entities.h says what each list entry means
 *  and, for everything worked out from the lists changing,
 *  what change makes it and what is missed.
 *
 *  All of what is remembered from one build to the next is
 *  a Scene3dEntityState: one the process keeps, or one a
 *  view makes. In the order of the file:
 *
 *  Leaning: a tank's pitch and roll from the ground under
 *  it.
 *  Effects: the state, the clock every age is kept on, the
 *  pause that makes a build compare nothing, where a tank's
 *  fireball has been, and puffs of smoke, dust and spray.
 *  Marks on the ground: track marks and soot as one mesh.
 *  Wakes: the white water boats and wading tanks leave, as
 *  another mesh made at every build.
 *  Tanks: tracks, recoil, exhaust, dust and wake from how a
 *  listed tank moved; wrecks, on land and on the water;
 *  explosions first seen, and the camera's shake.
 *  Birds: flocks that fly up out of a forest at what
 *  happens there in sight.
 *  The ground changing: smoking pillboxes, and trees and
 *  walls that went while in sight.
 *  Builders, and the squares they are building on.
 *  Then scene3dEntitiesBuildIn, which walks the three lists
 *  and then places everything remembered.
 *********************************************************/

#include "scene3d_entities.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "tilenum.h"

#include "scene3d_camera.h"
#include "scene3d_flood.h"
#include "scene3d_gpu.h"
#include "scene3d_ground.h"
#include "scene3d_swamp.h"
#include "scene3d_mesh.h"
#include "scene3d_palette.h"
#include "scene3d_swell.h"

#define PI_F     3.14159265359f
#define TWO_PI_F 6.28318530718f

/* World units to a map square, and to a game pixel. */
#define WORLD_PER_SQUARE 256.0f
#define WORLD_PER_PIXEL  16.0f
/* A tank is listed by its sprite's corner, this far before its centre. */
#define TANK_CENTRE_OFFSET 128.0f

const uint8_t kScene3dColourSelf[4] = { 104, 110, 126, 255 };
const uint8_t kScene3dColourAlly[4] = { 40, 184, 96, 255 };
const uint8_t kScene3dColourEnemy[4] = { 214, 50, 40, 255 };
const uint8_t kScene3dColourPlain[4] = { 214, 206, 186, 255 };

float scene3dEntityHeadingFromAngle(uint8_t angle) {
  return (float)angle * (TWO_PI_F / 256.0f);
}

/* Which way a listed shell faces. The frame says only which sixteenth of a
 * turn, and with free steering a shell flies at any of 256 angles, so the
 * full angle it is listed with is used when it lies in the frame's
 * sixteenth (as utilGetDir rounds, from 7 below a step to 8 above it), and
 * the frame alone when it does not, for a list that gives no angle. */
static float fxShellHeading(const struct screenBulletsObj *q) {
  int dir = q->frame - SHELL_DIR0;
  if (((((int)q->angle + 7) / 16) & 15) == dir) {
    return scene3dEntityHeadingFromAngle(q->angle);
  }
  return (float)dir * (TWO_PI_F / 16.0f);
}

bool scene3dEntityTankFrame(uint8_t frame, int *dir, uint8_t *flags) {
  uint8_t f = 0;

  if (frame >= TANK_EVIL_ADD + 2 * TANK_BOAT_ADD) return false;
  if (frame >= TANK_EVIL_ADD) {
    f |= SCENE3D_ENT_ENEMY;
  } else if (frame >= TANK_GOOD_ADD) {
    f |= SCENE3D_ENT_ALLY;
  } else {
    f |= SCENE3D_ENT_SELF;
  }
  if (frame & TANK_BOAT_ADD) f |= SCENE3D_ENT_ON_BOAT;
  if (dir != NULL) *dir = frame & (TANK_BOAT_ADD - 1);
  if (flags != NULL) *flags = f;
  return true;
}

static void setColour(Scene3dPlacement *p, const uint8_t rgba[4]) {
  memcpy(p->rgba, rgba, 4);
}

/* Starts a placement in the next free slot, or in `spare` once the caller's
 * array is full, so the count keeps running either way. */
static Scene3dPlacement *nextSlot(Scene3dPlacement *out, int maxOut, int count,
                                  Scene3dPlacement *spare) {
  Scene3dPlacement *p = (out != NULL && count < maxOut) ? &out[count] : spare;
  memset(p, 0, sizeof(*p));
  p->playerNum = SCENE3D_NO_PLAYER;
  return p;
}

static Scene3dGroundKind kindAt(const OverviewMap *om, float x, float z) {
  int mx, my;
  if (om == NULL || !(x >= 0.0f && x < (float)MAP_ARRAY_SIZE && z >= 0.0f &&
                      z < (float)MAP_ARRAY_SIZE)) {
    return SCENE3D_GROUND_UNSEEN;
  }
  mx = (int)x;
  my = (int)z;
  return scene3dGroundKindOfTile(om->tile[mx][my]);
}

/* Whether a list entry's square is no place a thing can be: the map's corner
 * squares and its outermost ring. A tank waiting to come back reports the
 * map's origin or its far corner, and such an entry is the tank being away,
 * not a tank standing there. */
static bool offMap(int mx, int my) {
  return mx <= 0 || my <= 0 || mx >= MAP_ARRAY_SIZE - 1 ||
         my >= MAP_ARRAY_SIZE - 1;
}

static bool isWaterKind(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_DEEP_SEA;
}

/* How much of the sea a square's water is, 0 or 1, and how far it is out in
 * open sea: 1 for the sea away from land, a half for the sea beside it, and
 * 0 for a river. */
static void fxSeaOf(const OverviewMap *om, int mx, int my, float *sea,
                    float *open) {
  int i, j;
  *sea = *open = 0.0f;
  if (mx < 0 || my < 0 || mx >= MAP_ARRAY_SIZE || my >= MAP_ARRAY_SIZE ||
      scene3dGroundKindOfTile(om->tile[mx][my]) != SCENE3D_GROUND_DEEP_SEA) {
    return;
  }
  *sea = 1.0f;
  *open = 1.0f;
  for (j = -1; j <= 1; j++) {
    for (i = -1; i <= 1; i++) {
      Scene3dGroundKind kind;
      if (mx + i < 0 || my + j < 0 || mx + i >= MAP_ARRAY_SIZE ||
          my + j >= MAP_ARRAY_SIZE) {
        continue;
      }
      kind = scene3dGroundKindOfTile(om->tile[mx + i][my + j]);
      if (!isWaterKind(kind) && kind != SCENE3D_GROUND_BOAT) {
        *open = 0.5f;
      }
    }
  }
}


/* ---- leaning ---- */

/* How far a corner of the hull may be taken to stand above or below the
 * middle. A corner hanging over a cliff's edge is not resting on the ground
 * far below it. */
#define LEAN_CORNER_REACH 0.30f

static float fxHeightAt(const Scene3dEntityState *es, const uint8_t *heights,
                        float x, float z);

/* Whether a tank at (x, z) leans on the shape of ground with no heights:
 * a crater's bowl, or the trench joined craters make. Not on a road, a
 * bridge or a base, which a tank crosses level, and not where any of the
 * squares whose middles lie round a corner of its hull is water, a boat or
 * a bridge: the ground there runs down in a bank to the water's bed, and a
 * tank by the water stands level. */
static bool fxShapeLeans(const OverviewMap *om, float x, float z,
                         float heading) {
  const float halfLong = SCENE3D_TANK_LENGTH * 0.5f;
  const float halfWide = SCENE3D_TANK_WIDTH * 0.5f;
  float fx = sinf(heading), fz = -cosf(heading);
  float rx = cosf(heading), rz = sinf(heading);
  Scene3dGroundKind own;
  int i, a, b;

  if (om == NULL) return false;
  own = kindAt(om, x, z);
  if (own == SCENE3D_GROUND_ROAD || own == SCENE3D_GROUND_BRIDGE ||
      own == SCENE3D_GROUND_BASE || own == SCENE3D_GROUND_BOAT ||
      isWaterKind(own)) {
    return false;
  }
  for (i = 0; i < 4; i++) {
    float along = (i < 2) ? halfLong : -halfLong;
    float across = (i & 1) ? halfWide : -halfWide;
    float cx = x + fx * along + rx * across;
    float cz = z + fz * along + rz * across;
    int mx = (int)floorf(cx - 0.5f), my = (int)floorf(cz - 0.5f);
    for (a = 0; a < 2; a++) {
      for (b = 0; b < 2; b++) {
        Scene3dGroundKind k =
            kindAt(om, (float)(mx + a) + 0.5f, (float)(my + b) + 0.5f);
        if (isWaterKind(k) || k == SCENE3D_GROUND_BOAT ||
            k == SCENE3D_GROUND_BRIDGE) {
          return false;
        }
      }
    }
  }
  return true;
}

/* The height a tank stands at and how it leans, from the ground under the
 * four corners of its hull: on heights, or with `shaped` on the shape of
 * the ground drawn with none (fxShapeLeans). */
static float tankOnGround(const Scene3dEntityState *es,
                          const uint8_t *heights, float x, float z,
                          float heading, bool shaped, float *pitch,
                          float *roll) {
  const float halfLong = SCENE3D_TANK_LENGTH * 0.5f;
  const float halfWide = SCENE3D_TANK_WIDTH * 0.5f;
  float fx = sinf(heading), fz = -cosf(heading); /* forward */
  float rx = cosf(heading), rz = sinf(heading);  /* to its right */
  float centre = fxHeightAt(es, heights, x, z);
  float h[4], mean, p, r;
  int i;

  *pitch = *roll = 0.0f;
  if (heights == NULL && !shaped) return centre;
  for (i = 0; i < 4; i++) {
    float along = (i < 2) ? halfLong : -halfLong;   /* front pair first */
    float across = (i & 1) ? halfWide : -halfWide;  /* left, then right */
    h[i] = fxHeightAt(es, heights, x + fx * along + rx * across,
                                 z + fz * along + rz * across);
    if (h[i] > centre + LEAN_CORNER_REACH) h[i] = centre + LEAN_CORNER_REACH;
    if (h[i] < centre - LEAN_CORNER_REACH) h[i] = centre - LEAN_CORNER_REACH;
  }
  p = atan2f((h[0] + h[1] - h[2] - h[3]) * 0.5f, 2.0f * halfLong);
  r = atan2f((h[0] + h[2] - h[1] - h[3]) * 0.5f, 2.0f * halfWide);
  if (p > SCENE3D_TANK_LEAN_MAX) p = SCENE3D_TANK_LEAN_MAX;
  if (p < -SCENE3D_TANK_LEAN_MAX) p = -SCENE3D_TANK_LEAN_MAX;
  if (r > SCENE3D_TANK_LEAN_MAX) r = SCENE3D_TANK_LEAN_MAX;
  if (r < -SCENE3D_TANK_LEAN_MAX) r = -SCENE3D_TANK_LEAN_MAX;
  *pitch = p;
  *roll = r;
  /* On a crest it rests on its middle; across a dip, on its corners. */
  mean = (h[0] + h[1] + h[2] + h[3]) * 0.25f;
  return mean > centre ? mean : centre;
}

/* ---- effects ---- */

#define FX_PUFFS         224   /* room for several damaged tanks' smoke
                                  beside the dust */
#define FX_BANGS         24
#define FX_PILLS         32
#define FX_WRECKS        6
/* A tank that blows up with a fireball breaks in two: its top half is
   thrown off with the fireball on an arc of its own, turning over and over,
   and comes down into the fireball's last explosion, while the hull is left
   as the wreck (Scene3dEntityTopHalf in scene3d_entities.h). */
#define FX_TOPS          6     /* top halves in the air at once */
#define FX_TOP_FIRES     16    /* fireballs one build looks at for them */
#define FX_TOP_START     0.4f  /* seconds after a tank blew up that a
                                  fireball seen by its wreck is the one it
                                  threw */
#define FX_TOP_NEAR      0.7f  /* and how near the wreck it is, squares */
#define FX_TOP_FOLLOW    0.6f  /* how far from where its top half last saw
                                  it a fireball may be listed next */
#define FX_TOP_SPEED     8.0f  /* the fastest a fireball is taken to go,
                                  squares a second */
#define FX_TOP_AHEAD     0.08f /* the longest the top half carries on the
                                  way its fireball was going, seconds,
                                  between the lists' steps */
#define FX_TOP_RATE      16.0f /* how quickly it closes on that, a second */
#define FX_TOP_STEP_TIME 0.04f /* seconds between a fireball's steps */
#define FX_TOP_SETTLE    0.55f /* the share of the way down after which it
                                  turns towards how it will lie */
#define FX_TOP_THUMP     0.04f /* how high it bounces as it lands, squares */
#define FX_TOP_THUMP_TIME 0.22f /* and for how long, seconds */
#define FX_TOP_SINK      2.2f  /* how far it sinks into the ground over its
                                  hull's last second, as the hull does, in
                                  how high its middle lies: all the way */
#define FX_TOP_UNDER     -0.30f /* how far under the deep sea's surface it
                                  goes before it is gone */
#define FX_TOP_LAND      0.40f /* the fewest seconds it takes coming down */
#define FX_TOP_LAND_FALL 0.18f /* and seconds more for each square it is up */
#define FX_TOP_LEAST     1.10f /* the fewest seconds it is in the air in all,
                                  so one off a fireball that soon goes off
                                  is still seen to go up and down */
#define FX_TOP_BOW       0.80f /* how far out to the side such a one goes */
#define FX_TOP_SAG       0.12f /* how much of its height over the hull it
                                  has lost FX_TOP_SAG_TIME past the peak */
#define FX_TOP_SAG_TIME  1.0f
#define FX_FELLED        16
#define FX_DEBRIS        12
#define FX_RIPPLES       48    /* rings on the water at once; see fxRingSlot
                                  for what happens when they are all in
                                  use */
#define FX_BUILDERS      8
#define FX_MARKS         720   /* marks there is room for: those kept at
                                  high and ultra quality */
#define FX_MARKS_BRIEF   360   /* and those kept at any other */
#define FX_DEFAULT_DT    (1.0f / 60.0f)
#define FX_DUST_EVERY    0.16f /* squares a tank moves for each puff of dust */
#define FX_DUST_LIFE     0.85f /* seconds */
#define FX_WAKE_LIFE     2.60f /* a boat's wake lies on the water this long */
#define FX_TRAIL_POINTS  40    /* places kept along each tank's wake */
#define FX_TRAIL_EVERY   0.14f /* squares the stern moves from one to the
                                  next */
#define FX_TRAIL_STERN   0.30f /* how far back from a boat's middle its wake
                                  starts, under the hull */
#define FX_TRAIL_BEAM    0.27f /* half the width of the wake where it starts */
#define FX_TRAIL_SPREAD  0.22f /* how far out each arm of the V moves for
                                  each square the boat went on */
#define FX_TRAIL_TOP     1.6f  /* squares a second at which a boat pushes
                                  hardest */
#define FX_WADE_LIFE     1.3f  /* a wading tank's wake lies this long */
#define FX_WADE_STERN    0.30f
#define FX_WADE_BEAM     0.30f
#define FX_WADE_PUSH     0.80f /* and is this strong beside a boat's */
#define FX_HANG_LIFE     1.15f /* smoke left by an explosion */
#define FX_JUMP          3.0f  /* a tank that moved further was put there */
#define FX_SMOKE_ARMOUR  5     /* a pillbox with this much or less smokes */
#define FX_FIRE_ARMOUR   3     /* and with this much or less burns */
#define FX_FLASH_REACH   1.30f /* how far ahead of a tank a shell still
                                  counts as just fired */
#define FX_TRACK_GAUGE   0.24f /* a track's middle, out from the tank's */
#define FX_TRACK_HALF    0.055f /* half a track mark's width */
#define FX_LINKS         12.0f /* track links to a square: the tank model's */
#define FX_RECOIL_TIME   0.28f /* seconds a gun takes to run back out */
/* The hull rocks back on its tracks as the gun fires, nose up, and settles:
 * a swing that dies away, FX_ROCK_TANK radians at its most (on a boat
 * FX_ROCK_BOAT), over FX_ROCK_TIME seconds. */
#define FX_ROCK_TANK     0.07f
#define FX_ROCK_BOAT     0.04f
#define FX_ROCK_TIME     0.6f
#define FX_ROCK_SETTLE   0.13f /* seconds the swing takes to die to a third */
#define FX_ROCK_RATE     15.7f /* radians a second: a swing in 0.4 s */
/* A tank wading with no boat makes a ring on the water as it wades in.
 * Moving, it leaves a small wake (FX_WADE_*); standing, it makes a gentle
 * ring round it every FX_RING_STILL seconds, the first FX_RING_SETTLE after
 * it stops, drawn FX_RING_SCALE the size of the rings a shell leaves. */
#define FX_RING_STILL    1.1f
#define FX_RING_SETTLE   0.3f
#define FX_RING_SCALE    0.95f
#define FX_RING_SINK     1.3f  /* and a tank going down, the size of a
                                  shell's */
#define FX_RING_GOING    0.25f /* squares a second, eased, that is moving */
/* At high and ultra quality a wading tank on the move also sends rings out
 * from its hull, gentle ones, one each FX_WADE_RING_EVERY squares it goes,
 * bigger the faster it goes, and one each time it turns FX_WADE_RING_TURN
 * radians on the spot. */
#define FX_WADE_RING_EVERY 0.55f
#define FX_WADE_RING_TURN  0.55f
/* What goes off in the water or beside it sends out a set of rings at high
 * and ultra quality: FX_BURST_RINGS of them, each a little after the one
 * before and smaller, so they follow one another out. With every place in
 * use, a ring that is not the first of its set takes only the place of one
 * at least FX_RING_SPARE through its life, which by then shows little, and
 * otherwise is not made (fxRingSlot). The lists do not tell a mine's explosion from a shell's (the map has lost the
 * mine by the time its explosion is listed), so both are the same size;
 * the open sea's rings are FX_BURST_SEA times a river's. */
#define FX_BURST_RINGS   3
#define FX_RING_SPARE    0.70f
#define FX_BURST_SEA     1.15f
#define FX_SHORE_REACH   0.6f  /* water this near a blast on land is rung */
#define FX_SHORE_RINGS   0.85f /* how big those rings are, of a splash's */
/* Birds in the forest. Only some areas of forest, FX_ROOST_AREA squares
 * across, hold birds at a time: FX_ROOST_SHARE in a hundred of them, picked
 * from where the area is and the clock, each area's turn changing every
 * FX_ROOST_TURN seconds. A flock bursts up out of one when something the
 * player can see happens there, and the area then holds none for
 * FX_ROOST_QUIET seconds. */
#define FX_FLOCKS        3     /* flocks in the air at once, at most */
#define FX_QUIETS        12    /* areas remembered as emptied */
#define FX_ROOST_AREA    4
#define FX_ROOST_SHARE   45u
#define FX_ROOST_TURN    150.0f
#define FX_ROOST_QUIET   60.0f
#define FX_FLOCK_LIFE    3.6f  /* seconds a flock is drawn */
#define FX_FLOCK_FADE    0.9f  /* and fades out over the last of them */
#define FX_FLOCK_UP      0.70f /* how far over the ground the birds start:
                                  in the trees' crowns */
#define FX_BIRD_FLAP     7.0f  /* wing beats a second */
/* Life about the water (fxDrawAmbient). Every turn below goes into
 * FX_CLOCK_WRAP a whole number of times, so nothing changes as the clock is
 * taken back. */
#define AMB_REACH        14    /* squares each way round the player's tank
                                  looked over */
#define AMB_BUBBLE_EVERY 6.25f /* a swamp square's turn, in each of which at
                                  most one bubble comes up in it */
/* In ten thousand of those turns, one does, by how the swamp's water is
 * drawn. Every swamp square that shows water bubbles (fxBubbleSpot), so the
 * odds are what keeps them few round a tank. The looks show water on
 * different shares of their swamp, so each has odds of its own. A skin's
 * mask has 60 in 1000. */
#define AMB_BUBBLE_ODDS_BUILT_IN  69u
#define AMB_BUBBLE_ODDS_MINIATURE 317u
#define AMB_BUBBLE_ODDS_MASK      600u
#define AMB_BUBBLE_SWELL 1.2f  /* seconds a bubble swells */
#define AMB_BUBBLE_RING  1.1f  /* and its ring spreads once it bursts */
#define AMB_BUBBLE_SIZE  0.05f /* across, full grown, in squares */
#define AMB_BUBBLE_RINGS 0.12f /* the ring's scale once spread */
#define AMB_BUBBLES_MAX  3     /* bubbles placed at once, at most: the
                                  nearest the player's tank */
#define AMB_BUBBLE_TRIES 12    /* places on its square a turn's bubble tries,
                                  the first on open water taken; with none,
                                  the square is looked over for its water
                                  (scene3dSwampFindWater) */
#define AMB_BUBBLE_INSET 0.12f /* none nearer a square's edge than this */
#define AMB_BUBBLE_KEPT  32    /* places found that are kept, so a bubble's
                                  place is looked for once and not at every
                                  build of its life */
#define AMB_ROOMS        256   /* swamp squares whose water was looked over
                                  (scene3dSwampFindWater) that are kept, so
                                  each is looked over once */
#define AMB_ROOM_SPOTS   8     /* places on each, a turn's bubble taking
                                  one */
#define AMB_GULL_AREA    10    /* squares across an area of sea a pair of
                                  gulls may wheel over */
#define AMB_GULL_TURN    80.0f /* each area's turn */
#define AMB_GULL_SHARE   30u   /* in a hundred areas, gulls that turn */
#define AMB_GULL_FADE    4.0f  /* seconds they fade in and out at its ends */
#define AMB_GULL_HEIGHT  2.3f  /* over the water */
#define AMB_GULL_KEEP    4.0f  /* none is drawn closer than this to the
                                  player's tank, seen from above */
#define AMB_GULL_COAST   3     /* squares from land, at most */
#define AMB_GULL_GROUPS  2     /* areas with gulls drawn at once, at most */
#define AMB_DUCK_AREA    8     /* squares across an area of river */
#define AMB_DUCK_TURN    160.0f /* each area's turn */
#define AMB_DUCK_SHARE   30u   /* in a hundred areas, ducks that turn */
#define AMB_DUCK_LAND    2.5f  /* seconds they glide in at its start */
#define AMB_DUCK_FLY     3.5f  /* and fly off for, at its end or scared */
#define AMB_DUCK_STARTLE 3.0f  /* an explosion this near scares them off */
#define AMB_DUCK_SHY     2.5f  /* and so does a tank or boat this near */
#define AMB_DUCK_QUIET   120.0f /* after which they come back at the
                                   area's next turn, no sooner */
#define AMB_DUCK_GROUPS  2     /* areas with ducks drawn at once, at most */
#define AMB_DUCKS_GONE   8     /* areas remembered as scared off */
#define AMB_DUCK_FLAP    10.0f /* wing beats a second */
#define FX_MARK_EVERY    0.30f /* squares of track mark to a piece */
#define FX_MARK_LIFE     60.0f /* seconds a track mark lasts, where marks do
                                  not last by their ground
                                  (scene3dTrackMarkLife) */
#define FX_MARK_LIFE_GRASS  150.0f /* and where they do: pressed turf */
#define FX_MARK_LIFE_SWAMP  100.0f /* mud, which closes over */
#define FX_MARK_LIFE_RUBBLE 200.0f /* loose grit */
#define FX_MARK_LIFE_CRATER 200.0f /* bare earth */
#define FX_MARK_LIFE_FLOOR  120.0f /* a forest's litter */
#define FX_MARK_LIFE_ROAD   3.0f   /* dust off the tracks on asphalt */
#define FX_SCORCH_LIFE   12.0f /* and a scorch mark: soot that blows away,
                                  since a dark patch that stayed would be
                                  taken for a crater, which is ground */
#define FX_MARK_LIFT     0.014f /* how far over the ground a mark lies */
#define FX_SCORCH_MAX    48    /* scorch marks kept; the rest are tracks */
#define FX_WRECK_NEAR    0.55f /* how close an explosion is to a tank that
                                  has gone for the tank to have blown up:
                                  on the tank itself */
#define FX_WRECK_WAIT    0.6f  /* seconds either may come before the other */
#define FX_BANG_NEW      2     /* an explosion first seen at a later stage
                                  than this was already burning when it came
                                  into the lists, and starts nothing */
#define FX_GAP           0.25f /* a build told it comes this long after the
                                  one before compares nothing with it */
#define FX_GAP_WALL      1.5   /* and so does one that comes more than this
                                  many seconds after it by the clock on the
                                  wall, which counts in whole seconds,
                                  whatever it was told */
#define FX_CLOCK_WRAP    4000.0f /* the clock is taken back by this, with
                                    every time kept from it, before a float
                                    holds it too coarsely */
#define FX_FIRES         192   /* places a fireball has been that are kept:
                                  one flies 40 steps and its trail burns on
                                  behind it, so this is four in flight at
                                  once. The oldest goes first, and none is
                                  kept longer than FX_FIRE_LIFE */
#define FX_FIRE_NEAR     0.3f  /* how far from where a fireball has been an
                                  explosion is still its trail: a step of
                                  the fireball's (48 of 256 to a square) and
                                  the sixteenth an explosion is kept to */
#define FX_FIRE_LIFE     3.0f
#define FX_FIRE_STEP     48    /* how far a fireball moves at a step, of 256
                                  to a square */
#define FX_LISTED        64    /* explosions of the last build remembered by
                                  where they were listed */
#define FX_STEP_MAX      0.5f  /* a tank that moved further in one build
                                  lays no mark across the gap */
#define FX_LOOK_EVERY    0.4f  /* seconds between looks at the whole map */
#define FX_WET_SINCE     512   /* squares remembered becoming water */
#define FX_FLOOD_EVENTS  512   /* craters filling noticed at one look */
#define FX_LOOKS_SEEN    2     /* looks a square must have been in sight
                                  for before a change to it is an event */
#define FX_FLASH_TIME    0.35f /* seconds a muzzle flash may last */
#define FX_WORK_TIME     1.6f  /* seconds a builder that has stopped is
                                  drawn at work */
#define FX_SHELLS        64
#define FX_WRECK_LIFE    7.0f
#define FX_SINK_LIFE     2.4f  /* seconds a tank lost on the water takes to
                                  go under */
#define FX_FELL_TIME     0.9f  /* seconds a tree takes to fall */
#define FX_FELL_LIFE     1.7f  /* and until it has sunk away */
#define FX_FELL_STANDS   1     /* a felled spot's rgba[2]: a stump, which
                                  does not fall */
#define FX_DEBRIS_LIFE   0.65f
#define FX_CANOPIES      4     /* parachutes coming down at once */
#define FX_CHUNKS        12    /* pieces of pillbox wall falling at once */
#define FX_PICKUPS       4     /* pillboxes going into tanks at once */
#define FX_GROW_TIME     1.0f  /* seconds new trees take to grow */
#define FX_GROW_FROM     0.08f /* how big they start, of how big they end */
#define FX_PICKUP_TIME   0.5f  /* seconds one takes */
#define FX_PICKUP_REACH  1.1f  /* a tank whose middle is this near a dead
                                  pillbox's square, each way, past the
                                  square's edge, may have picked it up: the
                                  game's reach (tank_pill_pickup_inset) is
                                  at most a square */
#define FX_CHUNK_FALL    0.5f  /* seconds a piece takes to tumble down */
#define FX_CHUNK_LIFE    1.3f  /* and until it has sunk away */
#define FX_LAND_DROP     0.25f /* seconds a builder that has landed is drawn
                                  coming down the last of the way under his
                                  parachute */
#define FX_CANOPY_FALL   0.5f  /* and his parachute then takes to fall in
                                  round him */
#define FX_CANOPY_LIE    0.6f  /* to lie on the ground */
#define FX_CANOPY_LIFE   1.4f  /* and until it has sunk away */
#define FX_LANDERS       4     /* craft rising away at once */
#define FX_HOVER_DROP    0.45f /* seconds a builder set down by a craft
                                  (SCENE3D_LANDING_HOVER) is drawn riding
                                  it down the last of the way */
#define FX_LANDER_WAIT   0.15f /* and the craft then hovers over him */
#define FX_LANDER_LIFE   1.15f /* and has risen away and faded by */
#define FX_LANDER_RISE   1.1f  /* squares it rises in that time */
#define FX_HOVER_BOB     0.03f /* how far a craft bobs up and down in
                                  flight */
#define FX_CHUTE_SIGHT   0.25f /* squares a builder under his parachute
                                  flies before the way he is flying is
                                  taken from it: the lists round him to a
                                  game pixel, a sixteenth of a square */
#define FX_CHUTE_LINE    0.75f /* and the furthest back along his flight it
                                  is measured from, so that it follows a
                                  flight that bends */
#define FX_CHUTE_TURN    3.0f  /* how quickly he turns to face it, per
                                  second */
#define FX_RIPPLE_LIFE   1.8f
#define FX_RIPPLE_FROM   0.18f /* how big a ring starts, of how big it ends */
#define FX_SHAKE_REACH   7.0f  /* an explosion further off shakes nothing */
#define FX_HOLD_TIME     1.6f  /* seconds the camera stays on its own wreck */
#define FX_SITES         8     /* squares being built on at once */
#define FX_SPARKS        16
#define FX_RAISE_TIME    0.55f /* seconds the boarding round a new wall or
                                  pillbox takes to come away from its foot
                                  to its top, course by course. The builder
                                  stands on the square for 20 game ticks
                                  (lgm_build_ticks), 0.4 s, from the moment
                                  the square changes, and takes a little
                                  longer to walk off it */
#define FX_RAISE_WAIT    0.06f /* and how long it stands whole first */
#define FX_WORK_LIFE     0.45f /* seconds the work on a square that is not
                                  boarded goes on: the builder's stand */
#define FX_SITE_NEAR     0.9f  /* the work stops early once no builder on
                                  foot is this near the square's middle */
#define FX_HAMMER_RATE   2.6f  /* hammer blows a second */
#define FX_SPARK_LIFE    0.16f
#define FX_WORK_REACH    0.3f  /* a builder this near the middle of a square
                                  being built, each way, is at work on it */
#define FX_FEET          16    /* builders on foot looked at for each site */
/* A tank's aerial is a damped spring each way (forward and to the right),
 * pulled towards a lean worked out from how its foot moves. */
#define FX_AERIAL_FREQ   8.5f  /* how fast it springs back, radians a second:
                                  a swing about 1.35 times a second */
#define FX_AERIAL_DAMP   0.28f /* of the damping that would stop it swinging
                                  past at all: it swings past two or three
                                  times, less each time, and settles */
#define FX_AERIAL_ACCEL  0.13f /* radians it leans for each square a second
                                  a second the foot gains, back as it
                                  speeds up and forward as it slows */
#define FX_AERIAL_SIDE   0.07f /* the same across: out of a turn */
#define FX_AERIAL_SPEED  0.06f /* and back for each square a second it goes
                                  forward, as if into a wind */
#define FX_AERIAL_MAX    0.55f /* the furthest it is drawn bent; it eases
                                  into this, never stopping short at it */
#define FX_AERIAL_EASE   10.0f /* how quickly the foot's speed and its gain
                                  follow the lists, which move a tank once a
                                  game tick and not every frame */
#define FX_AERIAL_SWAY   0.03f /* radians it sways by at rest */
#define FX_AERIAL_SWAY_RATE 1.3f /* and how fast, radians a second */
#define FX_AERIAL_JOLT   5.0f  /* radians a second an explosion on the tank
                                  throws the tip away from it */
#define FX_AERIAL_KICK   1.2f  /* and the gun going off throws it forward */
#define FX_AERIAL_STEP   (1.0f / 120.0f) /* the longest step the spring is
                                            moved by at once */
#define FX_AERIAL_DT_MAX 0.25f /* a longer frame moves it this far only */
/* Smoke from a damaged tank. How hurt it is, from SCENE3D_SMOKE_FROM (0) to
 * no armour at all (1), sets each of these between its two ends: the
 * seconds between puffs, how long each lasts, how big it is drawn, how fast
 * it climbs, and how far into its fading a puff is born (a puff's model is
 * thickest at its first stage, too thick to see a tank through, so this
 * smoke starts part faded, the more so the less hurt). Where on the hull it
 * starts is the models' (Scene3dFixedPoints: smokeZ and smokeHeight). */
#define FX_HURT_EVERY_0  0.20f
#define FX_HURT_EVERY_1  0.07f
#define FX_HURT_LIFE_0   1.00f
#define FX_HURT_LIFE_1   1.80f
#define FX_HURT_SIZE_0   0.55f
#define FX_HURT_SIZE_1   0.90f
#define FX_HURT_RISE_0   0.70f
#define FX_HURT_RISE_1   0.90f
#define FX_HURT_THIN_0   0.34f
#define FX_HURT_THIN_1   0.22f
#define FX_HURT_TRAIL    0.30f /* squares a second it is pushed back off the
                                  hull, so it streams behind a moving tank */
#define FX_PUFF_RADIUS   0.4f  /* about how far a puff of scale 1 reaches
                                  from its middle; a billow, 1 */
#define FX_CLEARED       0.97f /* a puff cleared this much from where the
                                  player aims is not drawn */
#define FX_OWN_SMOKE_SHRINK 0.45f /* the player's own smoke, thinned by c
                                     with the eye close, is drawn this
                                     times c smaller (scene3dOwnSmokeCut) */
/* Its shade, by how hurt: pale, grey from FX_HURT_GREY on, nearly black
 * from FX_HURT_BLACK on. Three shades, so a drawer that keeps a model of
 * each colour keeps three. With the classic 40 armour and SCENE3D_SMOKE_FROM
 * at a quarter, it starts pale at 30 armour (two shells), is grey from 20
 * and nearly black from 10. */
#define FX_HURT_GREY     0.33f
#define FX_HURT_BLACK    0.66f
/* A pillbox firing (fxPillShotFrom). The game puts a pillbox's shell
 * shell_start_add steps of shell_speed out from the pillbox's middle (5 of
 * 32 in 256, 0.625 of a square) and moves it a step on (0.125) in the same
 * game tick, so it is first listed 0.75 out along its line, or a step or two
 * further when a list is missed. A shell in no list the build before that
 * lies FX_PILL_FROM to FX_PILL_TO out from the middle of a pillbox with
 * armour, on a square in sight, and no more than FX_PILL_ASIDE off the line
 * from it, has just left it. The flash is at the wall FX_PILL_GUN_OUT out
 * from the middle the way the shell went, FX_PILL_GUN_HIGH up (the firing
 * slits), FX_PILL_FLASH_SCALE the size of a tank's, for FX_PILL_FLASH_TIME
 * seconds: about as long as a tank's flash lasts, which is while its shell
 * is within FX_FLASH_REACH. At ultra quality a little smoke rolls out of
 * the slit, a single puff for a pillbox that fired in the last
 * FX_PILL_SMOKE_AGAIN seconds. */
#define FX_PILL_FROM        0.45f
#define FX_PILL_TO          1.05f
#define FX_PILL_ASIDE       0.20f
#define FX_PILL_GUN_OUT     0.40f
#define FX_PILL_GUN_HIGH    0.29f
#define FX_PILL_FLASH_SCALE 0.75f
#define FX_PILL_FLASH_TIME  0.12f
#define FX_PILL_SHOTS       8     /* pillboxes' shots remembered at once */
#define FX_PILL_SMOKE_LIFE  1.4f
#define FX_PILL_SMOKE_AGAIN 0.30f
/* A tank hit (fxHitNote): the host's damage for it rose by more than
 * FX_HIT_RISE and still leaves it armour, and the tank is listed within
 * FX_HIT_WAIT seconds of being told. Where on the hull is taken from a shell
 * of the build before within FX_HIT_NEAR coming at it, or an explosion first
 * seen within FX_HIT_NEAR in the last FX_HIT_WAIT seconds. Sparks fly there
 * for FX_HIT_SPARK_LIFE seconds, drawn FX_HIT_SPARK_SCALE times a hammer's,
 * with a flash FX_HIT_FLASH_SCALE a gun's for FX_HIT_FLASH_TIME; the hull
 * shudders away from the hit, FX_HIT_SHUDDER radians at most (on a boat
 * FX_HIT_SHUDDER_BOAT), dying to a third every FX_HIT_SETTLE seconds and
 * still by FX_HIT_TIME; and its aerial's tip is thrown away from it at
 * FX_HIT_JOLT radians a second, on top of what the explosion throws. On the
 * hull: SCENE3D_TANK_LENGTH and _WIDTH, a little in, FX_HIT_HIGH up; on top,
 * FX_HIT_TOP up. */
#define FX_HIT_RISE         0.001f
#define FX_HIT_WAIT         0.25f
#define FX_HIT_NEAR         0.90f
#define FX_HIT_SPARK_LIFE   0.20f
#define FX_HIT_SPARK_SCALE  1.4f
#define FX_HIT_FLASH_TIME   0.09f
#define FX_HIT_FLASH_SCALE  0.45f
#define FX_HIT_SHUDDER      0.05f
#define FX_HIT_SHUDDER_BOAT 0.03f
#define FX_HIT_SETTLE       0.09f
#define FX_HIT_RATE         38.0f /* radians a second: a shake in 0.17 s */
#define FX_HIT_TIME         0.40f
#define FX_HIT_JOLT         4.0f
#define FX_HIT_HIGH         0.22f
#define FX_HIT_TOP          0.38f
/* A fresh crater (fxCraterSmokeOn): a square in sight seen to become a
 * crater kicks up earth and dust and then smokes thinly for
 * FX_SMOULDER_LIFE seconds, fading all the while. Craters that join side to
 * side are one patch and have one source between them: a new crater joined
 * to a patch that is still smoking, followed FX_PATCH_MOST squares out from
 * it at most, moves that patch's source towards the middle of its fresh
 * squares and starts its time again. There are never more than
 * FX_SMOULDERS; with all in use the one with least left gives way. A source
 * lets go a wisp every FX_SMOULDER_CYCLE seconds for each of its two or
 * three, each climbing FX_SMOULDER_RISE and leaning with the wind, and for
 * its first FX_SMOULDER_DUST seconds two low rolls of dust. With a tank or a
 * builder within FX_SMOULDER_CROWD squares the wisps are thinner and
 * smaller and the dust is left out, so neither is hidden. */
#define FX_SMOULDERS        6
#define FX_SMOULDER_LIFE    5.0f
#define FX_SMOULDER_CYCLE   1.5f
#define FX_SMOULDER_RISE    1.10f
#define FX_SMOULDER_DUST    1.4f
#define FX_SMOULDER_CROWD   0.75f
#define FX_SMOULDER_KICK    0.3f  /* seconds between a source's kicks of
                                     earth, however many squares join it */
#define FX_SMOULDER_EASE    2.5f  /* how quickly a source moves to its
                                     patch's middle, a share a second */
#define FX_PATCH_MOST       64
/* Splashes (fxSplashesOn). A tank seen to take a boat or to leave one: its
 * boat flag changes between two builds it is listed in, and within
 * FX_BOAT_WAIT seconds either way a square in sight within FX_BOAT_REACH of
 * it is seen to turn from a moored boat into river (taken) or from river
 * into a moored boat (left). Taken, rings go out from the hull and spray
 * is thrown up round it; left, gentler rings go out round the boat where it
 * lies. With no such square nothing is made: a boat flag that changes for
 * any other reason is not a boat pushed off or run ashore. And a tank with
 * no boat last listed on deep sea, from where it could not have gone out of
 * sight, that is listed no more has gone down: its hull sinks as a tank's
 * lost on the water does, with no blast, and the water closes over it with
 * a last set of rings FX_SINK_CLOSE of the way through. Air comes up as any
 * hull goes down on the water (FX_SINK_BUBBLES). */
/* A road just laid (fxRoadSettleOn). The square a builder on foot is seen
 * to turn into road under him is dark at first, as new surface is, and
 * settles into the road's own colour over FX_FRESH_LIFE seconds, while grit
 * rolls out low from its edges. Nothing shows before the square changes.
 * No more than FX_FRESH_MOST squares are settling at once: the oldest
 * gives way. */
#define FX_FRESH_LIFE       3.5f
#define FX_FRESH_MOST       6
#define FX_FRESH_HALF       0.50f /* how far out from its middle the dark
                                     reaches, in squares */
#define FX_BOAT_WAIT        0.5f
#define FX_BOAT_REACH       1.6f
#define FX_BOAT_SQUARES     6     /* squares seen to change remembered */
#define FX_SINK_CLOSE       0.70f
/* Air coming up from a hull going down on the water (fxDrawSinkBubbles),
 * with the splashes on (fxSplashesOn): FX_SINK_BUBBLES of the swamp's
 * bubbles over the hull, within its length and width, each coming up at a
 * time of its own. Many come up at first and fewer as it goes, the last few
 * after the water has closed over it, up to FX_SINK_BUBBLE_LATE seconds
 * after the hull has gone, and the later ones are smaller. Each swells over
 * FX_SINK_BUBBLE_SWELL seconds to FX_SINK_BUBBLE_SIZE across at most,
 * bursts, and leaves a gentle ring that spreads to FX_SINK_BUBBLE_RINGS
 * over FX_SINK_BUBBLE_RING seconds. The wreck is kept until the last ring
 * has spread (FX_SINK_BUBBLES_END), its hull drawn only for FX_SINK_LIFE. */
#define FX_SINK_BUBBLES      24
#define FX_SINK_BUBBLE_LATE  0.35f
#define FX_SINK_BUBBLE_SWELL 0.40f
#define FX_SINK_BUBBLE_RING  0.60f
#define FX_SINK_BUBBLE_SIZE  0.13f
#define FX_SINK_BUBBLE_RINGS 0.22f
#define FX_SINK_BUBBLES_END                                          \
  (FX_SINK_LIFE + FX_SINK_BUBBLE_LATE + FX_SINK_BUBBLE_SWELL +       \
   FX_SINK_BUBBLE_RING)
#define FX_CRATER_EVENTS    64    /* squares become craters noticed at one
                                     look */


/* The effects' colours, the palette's (scene3d_palette.h): those of the
 * palette a state was given (scene3dEntitiesSetPaletteIn), kept in the state
 * (FxColours) and filled in as each build starts and as time moves on
 * (fxUsePalette), each with the alpha it is drawn with. Each state has its
 * own, so views of different skins never colour each other's effects.
 * X(name, palette entry, alpha). */
#define FX_COLOUR_LIST(X)                       \
  X(kDust, FX_DUST, 255) \
  X(kMud, FX_MUD, 255) \
  X(kGrit, FX_GRIT, 255) \
  X(kWake, FX_WAKE, 255) \
  X(kHangSmoke, FX_SMOKE_HANG, 255) \
  X(kPillSmoke, FX_SMOKE_PILL, 255) \
  X(kPillSmokeDead, FX_SMOKE_PILL_DEAD, 255) \
  X(kHurtPale, FX_SMOKE_HURT_PALE, 255) \
  X(kHurtGrey, FX_SMOKE_HURT_GREY, 255) \
  X(kHurtBlack, FX_SMOKE_HURT_BLACK, 255) \
  X(kBrick, FX_BITS_BRICK, 255) \
  X(kTimber, FX_BITS_TIMBER, 255) \
  X(kChips, FX_BITS_CHIPS, 255) \
  X(kEarth, FX_BITS_EARTH, 255) \
  X(kConcrete, FX_BITS_CONCRETE, 255) \
  X(kMetal, FX_BITS_METAL, 255) \
  X(kBlastSmoke, FX_BLAST_SMOKE, 255) \
  X(kBlastSoot, FX_BLAST_SOOT, 255) \
  X(kGunSmoke, FX_GUN_SMOKE, 255) \
  X(kBurnSmoke, FX_BURN_SMOKE, 255) \
  X(kChar, FX_CHAR, 255) \
  X(kExhaust, FX_EXHAUST, 255) \
  X(kRoadDust, FX_DUST_ROAD, 255) \
  X(kRoadPuff, FX_DUST_ROAD, 170) \
  X(kEarthDust, FX_DUST_EARTH, 255) \
  X(kFloorDust, FX_DUST_FLOOR, 255) \
  X(kLeafGreen, FX_LEAF_GREEN, 255) \
  X(kLeafAutumn, FX_LEAF_AUTUMN, 255) \
  X(kOnGrass, TRACK_GRASS, 120) \
  X(kOnSwamp, TRACK_SWAMP, 130) \
  X(kOnRubble, TRACK_RUBBLE, 100) \
  X(kPressed, TREAD, 96) \
  X(kPressedFloor, TREAD_FLOOR, 104) \
  X(kPressedGrit, TREAD_GRIT, 92) \
  X(kWet, TREAD_WET, 172) \
  X(kScorch, SCORCH, 84) \
  X(kScorchRich, SCORCH_RICH, 100) \
  X(kRoadFresh, FX_ROAD_FRESH, 150) \
  X(kFoam, FX_WAKE_FOAM, 255) \
  X(kPillGunSmoke, FX_PILL_GUN_SMOKE, 255) \
  X(kCraterSmoke, FX_CRATER_SMOKE, 255)

typedef struct FxColours {
#define FX_COLOUR_MEMBER(name, key, alpha) uint8_t name[4];
  FX_COLOUR_LIST(FX_COLOUR_MEMBER)
#undef FX_COLOUR_MEMBER
} FxColours;

/* ---- ultra quality ----
 *
 * At ultra quality explosions, gunfire, fire and smoke are fuller: an
 * explosion is the blast of scene3dModelBlast with what it throws beside it
 * (scene3dModelThrown), each turned, sized and laid out by a hash of where
 * and when it went off so no two are alike; a tank blowing up adds a blast
 * of its own; smoke hangs longer and leans the way the clouds drift; wrecks,
 * badly damaged tanks and pillboxes burn in fuller flames with embers. */
#define FX_WIND_X       (-0.95f) /* the way the clouds drift over the sky: */
#define FX_WIND_Z       (-0.32f) /* west and a little north */
#define FX_THROWS       64     /* explosions in one build that throw things */
#define FX_BLASTS       6      /* tanks' blasts going off at once */
#define FX_BLAST_STEP   0.065f /* seconds a tank's blast shows each stage */
#define FX_BLAST_SCALE  2.0f

/* Burning blasts at ultra quality (FxBurn). The game's explosion is a square
 * across and gone in well under a second; what the view draws of it goes on
 * after that as the entity builder's own: billows of fire (SCENE3D_PUFF_FIRE)
 * that roll up out of it, cool from white-yellow through orange to deep red
 * and turn to smoke from the outside in, rising into a column and, for a big
 * blast, a mushroom with brown-grey smoke boiling out of its top; a glowing
 * heart (SCENE3D_BLAST_HEART) whose light fades as it cools; for a big blast
 * eleven streamers flung out of it; and then the smoke (SCENE3D_PUFF_BILLOW)
 * drifting downwind and thinning. A shell's burst grows to about a square
 * across and a square and a half high and burns for two or three seconds; a
 * tank's, a mine's or a pillbox's to three squares across and four or five
 * high, burning for six to eight seconds, its smoke higher still. Every
 * billow is worked out from its blast's age and a hash, so nothing is kept
 * of it but the blast. They are kept from hiding a fight: a billow is low
 * and thick only for its first moments, and at most FX_BURNS_LIVE burn at
 * their own pace (FX_BIG_LIVE of them big) and only so much smoke may hang
 * round the player's tank (FX_COVER_MOST): past either, the blast furthest
 * from the player's tank and furthest through its life is hurried to its
 * end, which thins it out within a second or two. FX_BURNS is the most kept
 * at all, the next pushing out the one most hurried along. */
#define FX_BURNS          20
#define FX_BURNS_LIVE     12
#define FX_BIG_LIVE       4
#define FX_COVER_NEAR     6.0f  /* squares round the player's tank that count */
#define FX_COVER_MOST     9.0f  /* how much smoke may hang there: a big blast
                                   at its thickest is about 4, a shell's 1 */
#define FX_HURRY          5.0f  /* how many times as fast a hurried one ages */
#define FX_SHELL_BILLOWS  3
#define FX_BIG_BILLOWS    14
#define FX_SHELL_FIRE     2.6f  /* seconds a shell's burst burns, at most */
#define FX_SHELL_SMOKE    12.0f /* and its smoke hangs after, at most */
#define FX_BIG_FIRE       7.5f
#define FX_BIG_SMOKE      15.0f
/* Near the player's own tank the fire and smoke that burn on must not hide
 * the fight (fxBurnNearness): within FX_NEAR_FULL squares of the tank or of
 * the line from the camera to it, once a blast's first FX_NEAR_PUNCH seconds
 * are over its fire is see-through and burns out FX_NEAR_GONE seconds after
 * it went off, and its smoke starts FX_NEAR_SMOKE stages thinner and goes as
 * much quicker; from there out to FX_NEAR_FROM it is less and less so, and
 * further off a blast is drawn in full. The nearness eases at
 * FX_NEAR_EASE a second, so a blast does not jump as the tank moves. And
 * the billows of every blast together may cover no more than FX_SCREEN_MOST
 * of the chase camera's picture (fxBurnScreen), the camera being taken to
 * stand FX_CAMERA_BACK behind the tank and FX_CAMERA_UP over it, looking at
 * a point FX_CAMERA_AHEAD in front of it, its picture FX_CAMERA_SPAN square
 * radians (scene3d_camera.h's chase camera). */
#define FX_NEAR_FULL      6.0f
#define FX_NEAR_FROM      12.0f
#define FX_NEAR_PUNCH     0.5f
#define FX_NEAR_GONE      1.5f
#define FX_NEAR_SMOKE     4.0f
#define FX_NEAR_EASE      3.0f
#define FX_NEAR_FIRE_SIZE 0.75f /* and its see-through fire this much smaller */
#define FX_SCREEN_MOST    0.20f
#define FX_CAMERA_BACK    3.4f
#define FX_CAMERA_UP      2.85f
#define FX_CAMERA_AHEAD   3.0f
#define FX_CAMERA_SPAN    1.57f
#define FX_BURN_NEAR      0.7f  /* a blast this near one begun in the last
                                   FX_BURN_AGAIN seconds is part of it */
#define FX_BURN_AGAIN     0.6f
/* A column of smoke from a burning wreck or pillbox (fxSmokeColumn): a billow
 * leaves the fire every FX_COLUMN_LIFE / count seconds and climbs, widening,
 * paling and leaning the way the wind blows, for FX_COLUMN_LIFE seconds,
 * breaking up as it nears the top. A wreck's goes on rising for that long
 * after the fire is out. */
#define FX_COLUMN_LIFE    9.0f
#define FX_WRECK_BILLOWS  14
#define FX_WRECK_TALL     9.0f
/* The smoke a gun leaves at ultra quality: billows rolled forward out of the
 * muzzle and to the sides, slowing, and left hanging. */
#define FX_GUN_BILLOWS    6
#define FX_GUN_SMOKE_LIFE 2.8f

/* Tanks and the ground at ultra quality. A tank on dry ground trails low
 * dust from the back of each track, more the faster it goes, the harder it
 * turns and the harder it sets off: pale off a road or rubble, earth brown
 * off grass, darker off a forest's floor; in swamp it throws mud. On a hard
 * turn or setting off hard on soft ground it flings clods. The dust drifts
 * the way the wind blows and thins out in a second or two, and starts part
 * thinned, so a tank is never hidden in its own. Its tracks leave prints of
 * their links on soft ground, pressed dark and filled with water in swamp,
 * whose bars fade out in a quarter of a minute (FX_TREAD_LIFE) and whose
 * strips last as long as the ground holds them (scene3dTrackMarkLife); on a
 * road they leave a streak of dust for a few seconds. A builder walking on
 * dry ground kicks up a little dust. Trees that fall are the ground
 * builder's own trees as they stood (scene3dGroundFelledAt), and leaves are
 * left in the air where they went. */
#define FX_TRACK_PUFFS  160    /* puffs kept for tracks' dust, beside
                                  FX_PUFFS */
#define FX_DUST_RATE    12.0f  /* puffs a second from each track at full
                                  churn */
#define FX_DUST_TOP     1.6f   /* squares a second that churns fully */
#define FX_DUST_HIGH    0.10f  /* how far over the ground a puff starts */
#define FX_CLOD_EVERY   0.28f  /* seconds between clods on a hard turn */
#define FX_TREAD_EVERY  0.12f  /* squares of print to a piece */
#define FX_TREAD_TURN   0.20f  /* radians turned that make a piece too */
#define FX_TREAD_LIFE   32.0f  /* seconds a print's bars are counted over:
                                  they are gone at 0.55 of it, however long
                                  the print's strips last after them */
#define FX_TREAD_HALF   0.060f /* half a print's width */
#define FX_TREAD_BAR    0.42f  /* of a link's length, a link's bar */
#define FX_LEAVES       24     /* drifts of leaves in the air at once */
#define FX_LEAF_LIFE    2.8f
#define FX_BUILDER_DUST 0.20f  /* squares a builder walks for each puff */

/* A tank's blast at ultra quality: its own explosion, bigger than a shell's,
 * where its wreck is left. */
typedef struct FxBlast {
  bool     used;
  bool     water;  /* it went down on the water: spray, not fire */
  bool     smoked; /* its smoke has been let go */
  float    pos[3];
  float    born;
  uint32_t seed;
} FxBlast;

/* A blast burning at ultra quality: see FX_BURNS. Its age is counted, not
 * kept as a time, so that it can be hurried along. */
typedef struct FxBurn {
  bool     used;
  bool     big;
  bool     streamers; /* it throws streamers: a tank, a mine, a pillbox */
  float    pos[3];    /* the ground under it */
  float    age;
  float    speed;     /* 1, or FX_HURRY once it has been hurried */
  uint32_t seed;
  const uint8_t *smoke; /* the colour of its smoke */
  /* How near it is to the player's tank and the camera behind it, 0 (as far
     as FX_NEAR_FROM or further) to 1 (within FX_NEAR_FULL), eased; below 0
     until first worked out. thin: its fire is drawn see-through
     (SCENE3D_PUFF_FIRE_THIN), which once begun it stays. */
  float    nearness;
  bool     thin;
} FxBurn;

/* A fresh crater's smoke: see FX_SMOULDERS. */
typedef struct FxSmoulder {
  bool     used;
  uint8_t  mx, my;   /* the square it began on */
  float    born;     /* the clock when it began, which its wisps keep time
                        by */
  float    fresh;    /* and when a crater last joined it */
  float    kicked;   /* and when it last kicked up earth */
  float    pos[3];   /* where it is: the ground under it */
  float    sum[2];   /* the middles of its fresh squares, added up */
  int      squares;  /* and how many */
  uint32_t seed;
} FxSmoulder;

/* What a builder is making on a square, from what the square was and is. */
typedef enum FxMake {
  FX_MAKE_NONE = 0,
  FX_MAKE_WALL,   /* a wall, new or mended: boarded */
  FX_MAKE_PILL,   /* a pillbox put down: boarded */
  FX_MAKE_REPAIR, /* a pillbox given armour */
  FX_MAKE_ROAD,
  FX_MAKE_BRIDGE,
  FX_MAKE_BOAT,
  FX_MAKE_FARM,   /* trees cut down */
  FX_MAKE_MINE    /* a mine laid, which the map memory shows */
} FxMake;

/* A square a builder is at work on. */
typedef struct FxSite {
  bool    used;
  uint8_t mx, my;
  uint8_t make;     /* FxMake */
  uint8_t kind;     /* the Scene3dGroundKind the square was made into */
  float   born;
  float   blow;     /* the hammer blows struck so far */
  float   puffAt;   /* the clock at its last puff of dust */
} FxSite;

typedef struct FxPuff {
  bool    used;
  float   pos[3];
  float   drift[3]; /* squares a second */
  float   heading;
  float   age, life;
  float   scale;
  uint8_t rgba[4];
  bool    hurt;     /* smoke from a damaged tank */
  bool    dust;     /* dust from tracks at ultra quality (SCENE3D_PUFF_DUST) */
  bool    own;      /* and that tank the player's own */
  bool    ownGun;   /* smoke out of the player's own gun at ultra quality */
  float   share;    /* how hurt that tank was, as fxHurtShare */
  float   thin;     /* 0..1, how far into its fading it was born */
  /* At ultra quality: drawn as a billow of smoke (SCENE3D_PUFF_BILLOW), how
     quickly its drift along the ground dies away (a share a second) and how
     much bigger it has grown by the end of its life. */
  bool    billow;
  float   drag;
  float   grow;
} FxPuff;

/* What is remembered of each tank from one build to the next. */
typedef struct FxTank {
  bool    seen;      /* it was in the last build */
  bool    inSight;   /* when it was last listed, it stood where it could
                        not have gone out of the player's sight by moving */
  float   firedAt;   /* the clock when a new shell appeared at its muzzle; 0
                        for never */
  uint8_t flags;
  float   x, y, z, heading;
  float   owed;      /* distance moved that has not made a puff yet */
  float   speed[2];  /* how fast each track runs, squares a second, eased */
  float   links[2];  /* how many links each track has run */
  float   linksStep[2]; /* how far each ran in the last build that moved
                           time on, which blurs it */
  double  run[2];    /* the same, never wrapped */
  float   recoil;    /* 1 as the gun fires, running down to 0 */
  float   smoke;     /* seconds until the next puff of exhaust */
  float   hurtIn;    /* seconds until the next puff of smoke from damage */
  float   wake;      /* 0..1, how hard a boat is pushing */
  float   ringIn;    /* seconds until the next ring round it wading */
  float   ringRun;   /* squares waded and radians turned on the spot since */
  float   ringTurn;  /* the last ring from its hull (high and ultra) */
  float   rockAt;    /* the clock when its hull last rocked back; 0 for
                        never */
  float   markX, markZ; /* where its last track mark ended */
  bool    marking;
  /* At ultra quality: the heading its last track mark ended at and how far
     each track had run there (links, as run counts them, kept within 64),
     the seconds until each track's next puff of dust, how fast it goes and
     gains speed (both eased), and the seconds until it next throws clods. */
  float   markHeading;
  float   markRun[2];
  float   dustIn[2];
  float   pace, gain;
  float   clodIn;
  float   goneAt;    /* the clock when it left the list; 0 for not waiting */
  /* Its aerial: how far the tip is bent towards the front and towards the
     right, radians, how fast each is changing, and how fast the aerial's
     foot moves over the ground (world x and z, squares a second) and gains
     speed (squares a second a second), both eased. */
  float   bend[2], bendRate[2];
  float   footVel[2], footAcc[2];
  /* A hit (fxHitNote): the clock when the host's damage for it rose, 0 for
     none waiting; the clock when it was shown, 0 for never; and where on
     the hull, forward, to the right and up from its middle on the ground,
     squares, with the way out from there (forward and right, a length of
     1, or 0 for the top). */
  float   hitOwed, hitAt;
  float   hitAlong, hitAcross, hitHigh;
  float   hitOut[2];
  /* Its boat flag changed (fxBoatSplashes): the clock when, 0 for nothing
     waiting; whether it came on; and where the tank was, on the water. */
  float   boatAt;
  bool    boatOn;
  float   boatX, boatZ;
  /* How much its hull is let down by the swamp's water under it or lifted
     by the rubble, and pitched and rolled more for it (fxSettle), eased. */
  float   settle[3];
  /* Where its tracks were in the swamp's water, for the rings they make
     going in and coming out, and where it was then. */
  Scene3dSettleRings rings;
  float   ringX, ringZ;
} FxTank;

#define FX_RUBBLE_KEPT 12 /* rubble squares whose tops are kept */

/* A mark on the ground. A track mark runs from (ax, az) to (bx, bz) as two
 * strips; a scorch mark is a disc round (ax, az) of radius bx. y holds the
 * ground's height under each of its eight corners (a scorch's last is its
 * middle), read once when the mark is made. */
typedef struct FxMark {
  uint8_t kind; /* 0 none, 1 track, 2 scorch, 3 a road just laid: drawn as
                   a scorch made at ultra quality is, and gone in
                   FX_FRESH_LIFE */
  bool    rich; /* a scorch made at ultra quality: darker in the middle and
                   fading through a ring to its edge; a track mark made at
                   ultra quality: a print of the tracks' links, which
                   follows the tank's heading at each end (ha, hb) and has a
                   bar across it where each link was laid (runA, runB, each
                   track's run at the two ends) */
  bool    wet;  /* that print is in swamp: filled dark with water */
  bool    brief; /* a track mark that begins to fade at once: dust on a
                    road */
  float   life; /* seconds a track mark lasts */
  float   ha, hb;
  float   runA[2], runB[2];
  uint8_t rgba[4];
  float   born;
  float   ax, az, bx, bz;
  float   y[9];
} FxMark;

typedef struct FxSpot {
  bool    used;
  float   pos[3];
  float   heading, scale;
  float   born;
  float   life; /* a ring's seconds, where not FX_RIPPLE_LIFE (0) */
  uint8_t param;
  uint8_t rgba[4];
} FxSpot;

/* The top half of a wreck, thrown off with the tank's fireball
   (Scene3dEntityTopHalf in scene3d_entities.h). */
typedef struct FxTop {
  bool  used;
  float born;     /* the clock when it was thrown */
  float fire[2];  /* where its fireball was last listed, x and z */
  float fireAt;   /* the clock when it was first listed there */
  float vel[2];   /* the way the fireball goes, squares a second */
  int   wreck;    /* its hull: es->wreck[wreck], so long as that was made */
  float wreckBorn; /* at this clock; a slot made again is another's */
  bool  dusted;   /* it has thrown up dust as it landed */
  Scene3dEntityTopHalf half;
} FxTop;

/* A place a boat's stern, or a wading tank's, went through: the water there
 * is white for a while. */
typedef struct FxTrailPoint {
  float x, y, z;  /* y is the water's surface */
  float born;
  float life;     /* seconds the white water there lasts */
  float push;     /* 0..1, how hard it was pushing through the water */
  float beam;     /* half the width of the wake where it starts */
  float pace;     /* squares a second it was going, eased */
  float seed;     /* 0..1, so no two places are quite alike */
} FxTrailPoint;

/* The wake a tank leaves: the places its stern went through, the newest at
 * pt[(next + FX_TRAIL_POINTS - 1) % FX_TRAIL_POINTS], and while it is in the
 * build and pushing through water, where its stern is now. */
typedef struct FxTrail {
  FxTrailPoint pt[FX_TRAIL_POINTS];
  int          next, count;
  bool         live;
  FxTrailPoint head;
} FxTrail;

struct Scene3dEntityState {
  bool     leanInMatrix;
  bool     effectsOff;
  bool     birdsOff; /* the host has no birds */
  bool     gullsHidden, ducksHidden; /* the skin has none of its own
                                        (scene3dEntitiesSetWaterBirdsIn) */
  bool     hurtSmokeOff; /* damaged tanks give off no smoke or fire */
  bool     hullFollows;  /* scene3dEntitiesSetHullFollowsIn */
  bool     turretLand, turretBoat; /* scene3dEntitiesSetTurretsIn */
  uint32_t aliveOff; /* SCENE3D_ALIVE_* the skin turns off
                        (scene3dEntitiesSetAliveOffIn) */
  bool     baseRise; /* a tank rides up on a base (scene3dEntitiesSetBaseRiseIn) */
  bool     haveDt;
  bool     built;
  bool     gap;     /* too long has passed since the last build to compare
                       this one with it */
  bool     started; /* there has been a build since the last reset */
  bool     gapNoted; /* the caller said builds were missed */
  bool     wallOff;  /* the clock on the wall is not read: the host steps
                        its own time */
  bool     selfTold; /* the caller said, for the next build, whether the
                        player's own tank is alive */
  bool     selfAlive;
  bool     saidKnown; /* a build has been told whether the own tank is
                         alive, and saidAlive is what the last one told was.
                         The caller's word, not anything made out from the
                         lists: a pause does not forget it */
  bool     saidAlive;
  double   builtWall; /* the clock on the wall at the last build, seconds; 0
                         for none */
  /* Where a tank's fireball has been listed (fxIsFireballEntry). */
  struct {
    float x, z;
    float at; /* the clock; 0 for an empty slot */
  } fire[FX_FIRES];
  /* The shells in flight in the last build, to tell a new one, and the
     player whose tank fired each, as far as it is known from seeing it
     new at a muzzle (SCENE3D_NO_PLAYER for not known). */
  struct {
    float   x, z;
    uint8_t frame;
    uint8_t owner;
  } shell[FX_SHELLS];
  /* How far each player's tank's barrel is raised (Raising the barrel in
     scene3d_entities.h), and whether it has been since the tank was last
     away from the lists. */
  struct {
    bool  known;
    float lift;
  } gunLift[MAX_TANKS];
  /* Each tank's hull while it keeps to the way it travels (fxHull): which
     way it faces, radians, and whether that was worked out in the last
     build; and how its aim is turning: where it aimed in the last build,
     how fast the aim turns, radians a second clockwise (0 while it is not
     known to be turning), how long the aim has gone unchanged, and whether
     it changed since it last stood still, so that time is a turn's. */
  struct {
    bool  known;
    float heading;
    float aim;
    float rate;
    float still;
    bool  turning;
  } hull[MAX_TANKS];
  int      shellCount;
  /* Where the last build's explosions were listed, 256 to a square. */
  struct {
    uint16_t x, z;
  } listed[FX_LISTED];
  int      listedCount;
  /* What the frames are drawn with (scene3dEntitiesSetDetailIn); until
     it is given, the medium level's values. */
  bool          detailSet;
  Scene3dDetail detail;
  bool     swellTold;  /* swellTime has been given */
  float    swellTime;  /* the time the frames are drawn at, which a boat
                          rides the swell by */
  bool     miniature;  /* the look is the miniature one, whose own trees
                          fall where a forest goes */
  bool     skinBursts; /* the explosion is a skin's, which is drawn as at
                          high quality */
  bool     waterFire;  /* an explosion on the water is drawn as on land as
                          well as its splash (scene3dEntitiesSetWaterFireIn) */
  /* How the swamp's water is drawn, so that a bubble comes up from it
     (scene3dEntitiesSetSwampIn): the surfaces a skin gives an image for,
     and the skin's mask of its swamp image's water, swampSide across, 0
     for none. */
  uint32_t swampImages;
  int      swampSide;
  float    swampRepeat;
  uint8_t  swampWater[SCENE3D_ENTITY_SWAMP_SIDE * SCENE3D_ENTITY_SWAMP_SIDE];
  uint32_t swampGen;   /* counts the changes to the above */
  /* The places bubbles were last found (fxBubbleSpot), each under what it
     was found from: its square, its turn's hash, and a hash of the ground
     round it and of how the swamp was drawn. */
  struct {
    int32_t  mx, my;
    uint32_t h, from;
    bool     found;
    float    x, z, reach;
  } bubbleKept[AMB_BUBBLE_KEPT];
  int      bubbleKeptCount, bubbleKeptNext;
  /* The swamp squares looked over for their water, as above. */
  struct {
    int32_t  mx, my;
    uint32_t from;
    uint8_t  count;      /* places found, 0 for none */
    float    reach;
    float    spot[AMB_ROOM_SPOTS][2];
  } room[AMB_ROOMS];
  int      roomCount, roomNext;
  uint8_t  landing;    /* how a builder lands, SCENE3D_LANDING_* */
  float    seaDrop;    /* how far the deep sea's surface lies below a
                          river's, and a river's bed below its surface, 0
                          for the built-in (scene3dEntitiesSetWaterIn) */
  float    riverBed;
  /* The forest's trees (scene3dEntitiesSetTreesIn): how many kinds it
     picks between, a bit for each the skin gives, which fall whole, and
     whether the rest are the miniature look's firs, which snap off over a
     stump, or the round trees, which fall whole. */
  int      treeSlots;
  uint32_t treeGiven;
  bool     treeFirs;
  bool     treeTold;
  FxBlast  blast[FX_BLASTS];
  FxBurn   burn[FX_BURNS];
  float    dt;
  float    clock;
  uint32_t random;
  FxTank   tank[MAX_TANKS];
  /* How damaged each player's tank is, as the host said
     (scene3dEntitiesSetDamageIn), and whether it said. */
  float    hurt[MAX_TANKS];
  bool     hurtKnown[MAX_TANKS];
  FxPuff   puff[FX_PUFFS + FX_TRACK_PUFFS]; /* the last FX_TRACK_PUFFS are
                                               tracks' dust at ultra
                                               quality */
  struct {
    float x, z;
    float seenAt; /* the clock when it was first seen, 0 for an empty slot */
    bool  smoked;
    bool  fresh;  /* it was first seen as it went off */
  } bang[FX_BANGS];
  FxSpot   wreck[FX_WRECKS];
  /* Which wrecks have broken in two: drawn as the hull alone. */
  bool     wreckBroken[FX_WRECKS];
  FxTop    top[FX_TOPS];
  FxSpot   felled[FX_FELLED];
  FxSpot   leaves[FX_LEAVES];
  FxSpot   debris[FX_DEBRIS];
  FxSpot   canopy[FX_CANOPIES];
  FxSpot   lander[FX_LANDERS];
  FxSpot   chunk[FX_CHUNKS];
  /* Squares that have just become forest, their trees growing: one to a
     square, its middle and the ground's height there. */
  FxSpot   grow[SCENE3D_GROWING_MAX];
  /* Craters in sight that have just filled with water, at ultra quality
     (scene3d_flood.h): the square, the sides that were water when it
     turned, which neighbours were crater or water, when, how fast its
     front runs, and the height of the ground there. */
  struct {
    bool    used;
    uint8_t mx, my, sides, basin;
    bool    road;   /* a road whose look changed beside it */
    float   born;
    float   speed;
    float   ground;
    float   time[9]; /* when the water reaches its nine points
                        (scene3dFloodTimes), kept until the records change */
    float   end;     /* when its body stops playing */
  } flood[SCENE3D_FLOODING_MAX];
  /* Changes whenever the records or their times do, for the drawer's copy
     of them (scene3dEntitiesFloodMapIn). */
  uint32_t floodRevision;
  /* Squares in sight seen to become water lately (river, sea, a bridge's
     or a boat's square from anything else), and when: water that came
     after a body of craters began filling is not water the body fills
     from. A ring, the oldest giving way. */
  struct {
    uint8_t x, y, set;
    float   at;
  } wetSince[FX_WET_SINCE];
  int wetSinceNext;
  /* Dead pillboxes going into the tank that drove over them: from where
     the pillbox stood (x, y, z) to the tank's middle (tx, tz). */
  struct {
    bool    used;
    float   x, y, z, tx, tz;
    float   born;
    uint8_t rgba[4];
  } pickup[FX_PICKUPS];
  FxSpot   ripple[FX_RIPPLES];
  FxSmoulder smoulder[FX_SMOULDERS];
  /* Squares in sight seen to turn from a moored boat into river or back
     (fxBoatSplashes): the square, which, and the clock; 0 for an empty
     slot. */
  struct {
    uint8_t x, y;
    bool    moored; /* it became a moored boat */
    float   at;
  } boatSquare[FX_BOAT_SQUARES];
  /* How many boats have been seen taken and left since the last reset. */
  uint32_t boatsTaken, boatsLeft;
  FxTrail  trail[MAX_TANKS];
  Scene3dMesh wakeMesh; /* the trails as white water, made at every build */
  /* Flocks in the air: where they burst from and which way they fly. The
     birds in each are worked out from its seed and its age. */
  struct {
    bool     used;
    float    x, y, z, heading;
    float    born;
    uint32_t seed;
  } flock[FX_FLOCKS];
  /* Areas of forest a flock has gone from, and when. */
  struct {
    uint8_t ax, ay;
    float   at; /* 0 for an empty slot */
  } quiet[FX_QUIETS];
  /* Areas of river whose ducks were scared off: when, and from where, so
     that they fly away from it. */
  struct {
    uint8_t ax, ay;
    float   at; /* 0 for an empty slot */
    float   fromX, fromZ;
  } duckGone[AMB_DUCKS_GONE];
  /* Where the player's tank was last listed, round which life about the
     water is looked for; haveCentre is false until it has been. */
  bool     haveCentre;
  float    centre[2];
  /* With no tank of the player's listed yet, where the eye was at the clock
     eyeCentreAt, which life is looked for round while the clock stands
     still, so that moving the camera round a paused world changes none of
     it; eyeCentreHeld is false until the eye has been used. */
  bool     eyeCentreHeld;
  float    eyeCentre[2];
  float    eyeCentreAt;
  struct {
    bool  used, claimed;
    float x, z, heading;
    float walked;  /* squares, for the stride */
    float still;   /* seconds since it last moved */
    float dustAt;  /* walked, at its last puff of dust */
    bool  knowsTile; /* tile is what stood on the square (tileX, tileY) it
                        was on in the last build */
    bool  chute;     /* drawn under his parachute in the last build */
    float landedAt;  /* the clock when he was seen to land, 0 for none or
                        once his parachute has come down */
    float landHeading; /* the way he faced as he came in */
    float flyX, flyZ; /* under his parachute: a place he flew over, at most
                         FX_CHUTE_LINE behind him, that the way he is flying
                         is measured from */
    bool  flyAimed;   /* and he has been turned to face it */
    uint8_t tileX, tileY, tile;
    bool  tileMine;  /* and whether the map memory showed a mine there */
  } builder[FX_BUILDERS];
  const OverviewMap *tileMap; /* the map the builders' tiles were read from */
  FxSite   site[FX_SITES];
  FxSpot   spark[FX_SPARKS];
  /* The pillboxes with little armour, found again when the map changes. */
  struct {
    uint8_t mx, my, armour;
  } pill[FX_PILLS];
  int      pillCount;
  /* Pillboxes that have just fired (fxPillShotFrom): the square, the way
     the shell went, and the clock when it was first listed; 0 for an empty
     slot. */
  struct {
    uint8_t mx, my;
    float   heading, at;
  } pillShot[FX_PILL_SHOTS];
  unsigned pillGeneration;
  const OverviewMap *pillMap;
  int      pillAge;
  /* What stood on every square at the last look, to find what has changed:
     the Scene3dGroundKind, with FX_KIND_LIVE added while it is in sight and
     in FX_KIND_LOOKS how many looks it has been in sight for. */
  uint8_t  kind[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
  /* The tile each square had at the last look, read with kind. */
  uint8_t  lookTile[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
  /* Whether any square of each column (kind[x]) was in sight at the last
     look: a column with none then, none that may be now and no tile changed
     is passed over, since nothing in it can have changed. */
  bool     kindColumnLive[MAP_ARRAY_SIZE];
  /* The colour the host gave (its record's itemColour) to each square with
     a pillbox on it at the last look, kept while the pillbox stands there:
     the host's list may drop the square before the look that finds the
     pillbox gone, and the pillbox picked up is drawn in this colour. */
  Scene3dGroundItemColour pillHost[SCENE3D_GROUND_ITEM_COLOURS];
  int      pillHostCount;
  const OverviewMap *kindMap;
  unsigned kindGeneration;
  bool     haveKinds;
  float    kindLookAt; /* the clock at the last look that counted */
  /* Marks on the ground and the mesh made of them. */
  FxMark   mark[FX_MARKS];
  int      markNext;
  bool     marksChanged;
  float    marksBuiltAt;
  float   marksBriefUntil; /* the clock when the last track mark that
                              begins to fade at once is gone: until then
                              the mesh is made again often, so that it
                              fades evenly */
  Scene3dMesh marksMesh;
  uint32_t marksRevision;
  /* The most vertices and indices the marks' mesh can have for the marks it
     held when it was last made (scene3dEntitiesMarksMostIn). */
  uint32_t marksMostVerts, marksMostIndices;
  /* Where tanks and builders stood in the last build: the trees round
     them are drawn thinned. */
  float    clear[SCENE3D_CLEARINGS_MAX][4];
  int      clearCount;
  int      clearOwn; /* how many of them, first, are the player's own */
  /* Which of them is the player's own tank, -1 for none: the trees between
     it and the eye are tinged over it (scene3dEntitiesSelfClearingIn). */
  int      clearSelf;
  /* For the camera. */
  float    shake;
  bool     selfSeen;
  float    selfPos[3];
  float    selfHeading; /* and which way it faced */
  float    selfWreckAt; /* the clock when the player's own tank blew up */
  float    selfWreckPos[3];
  /* The player's own tank went down in deep sea with no boat under it, and
     its hull is drawn sinking there: set with its wreck, and cleared once
     the tank is seen or told alive again, or a stretch is forgotten without
     its death in it (scene3dEntitiesSelfSankIn). */
  bool     selfSank;
  /* Where the eye is (scene3dEntitiesSetEyeIn), and whether it is known:
     the own tank's smoke is thinned with the eye close to it. */
  float    eye[3];
  bool     eyeKnown;
  /* The ground this state's heights are read from: a view's own record of
     its map, or NULL for the one the process keeps. */
  const Scene3dGroundSeen *ground;
  /* Where things are put on the models, as the host said
     (scene3dEntitiesSetPointsIn), and whether it said: the built-in models'
     points until it does. */
  bool               havePoints;
  Scene3dFixedPoints points;
  /* The palette its effects are coloured from, as the host said
     (scene3dEntitiesSetPaletteIn), and whether it said: the built-in one
     until it does. */
  bool               havePalette;
  Scene3dPalette     palette;
  /* The effects' colours from that palette (fxUsePalette). */
  FxColours          colours;
  /* The light the last build's explosions, gunfire and fires give at high
     and ultra quality (scene3dEntitiesLightsIn). */
  Scene3dBlastLight  light[SCENE3D_BLAST_LIGHTS_MAX];
  int                lightCount;
  /* What pushes small things on the ground aside at ultra quality
     (scene3dEntitiesPushesIn). */
  Scene3dPush        push[SCENE3D_PUSHES_MAX];
  int                pushCount;
  /* The rubble squares tanks have ridden over lately: what lies on each as
     its ground is built (scene3dGroundRubbleTopsIn), under what it was
     built from (scene3dGroundRubbleKeyIn). A ring, the oldest giving way. */
  struct {
    bool     used;
    int16_t  mx, my;
    uint32_t key;
    uint8_t  tops[SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID];
  } rubble[FX_RUBBLE_KEPT];
  int                rubbleNext;
};

/* The state every call without a state of its own works on. */
static Scene3dEntityState gDefault;

static Scene3dEntityState *fxOf(Scene3dEntityState *state) {
  return state != NULL ? state : &gDefault;
}

/* The built-in models' points, as scene3dFixedPointsBuiltIn gives them, in
 * the order Scene3dFixedPoints lists them. A constant, so that states on two
 * threads read it without either writing it. */
static const Scene3dFixedPoints kBuiltInPoints = {
  SCENE3D_TANK_MUZZLE_HEIGHT, SCENE3D_MUZZLE_AHEAD,
  SCENE3D_AERIAL_X, SCENE3D_AERIAL_Z, SCENE3D_AERIAL_FOOT,
  SCENE3D_EXHAUST_X, SCENE3D_EXHAUST_Z, SCENE3D_EXHAUST_HEIGHT,
  SCENE3D_HURT_SMOKE_Z, SCENE3D_HURT_SMOKE_HEIGHT,
  SCENE3D_BOAT_DECK_HEIGHT, SCENE3D_BEAM_FOOT, 1.0f,
  true, true,
  true, SCENE3D_TANK_MUZZLE_HEIGHT, SCENE3D_GUN_PIVOT_AHEAD,
  SCENE3D_WRECK_TOP_REST
};

/* The points this state puts things at on the models. */
static const Scene3dFixedPoints *fxPoints(const Scene3dEntityState *es) {
  return es->havePoints ? &es->points : &kBuiltInPoints;
}

void scene3dEntitiesSetPointsIn(Scene3dEntityState *state,
                                const Scene3dFixedPoints *points) {
  Scene3dEntityState *es = fxOf(state);
  es->havePoints = points != NULL;
  if (points != NULL) es->points = *points;
}

void scene3dEntitiesSetPoints(const Scene3dFixedPoints *points) {
  scene3dEntitiesSetPointsIn(NULL, points);
}

/* The effects' colours from this state's palette. */
static void fxColoursOf(const Scene3dEntityState *es, FxColours *out) {
  const Scene3dPalette *p =
      es->havePalette ? &es->palette : &kScene3dPaletteBuiltIn;
#define FX_COLOUR_FILL(name, key, alpha)                \
  memcpy(out->name, p->colour[SCENE3D_PALI_##key], 3); \
  out->name[3] = alpha;
  FX_COLOUR_LIST(FX_COLOUR_FILL)
#undef FX_COLOUR_FILL
}

/* Fills in the effects' colours this state's builds use. */
static void fxUsePalette(Scene3dEntityState *es) {
  fxColoursOf(es, &es->colours);
}

void scene3dEntitiesSetPaletteIn(Scene3dEntityState *state,
                                 const Scene3dPalette *palette) {
  Scene3dEntityState *es = fxOf(state);
  es->havePalette = palette != NULL;
  if (palette != NULL) es->palette = *palette;
  fxUsePalette(es);
}

void scene3dEntitiesSetPalette(const Scene3dPalette *palette) {
  scene3dEntitiesSetPaletteIn(NULL, palette);
}

/* The ground's height as this state's view draws it. */
static float fxHeightAt(const Scene3dEntityState *es, const uint8_t *heights,
                        float x, float z) {
  return scene3dGroundHeightAtIn(es->ground, heights, x, z);
}

/* The water's surface over the ground of a square of `kind`: a river's
 * level, and the deep sea's the skin's SeaDrop below it. */
static float fxWaterLevelOf(const Scene3dEntityState *es,
                            Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_DEEP_SEA ? SCENE3D_SEA_LEVEL - es->seaDrop
                                         : SCENE3D_RIVER_LEVEL;
}

/* The same at (x, z): with a SeaDrop, the water's surface as the ground
 * builder lays it, blended evenly between the middles of the water squares
 * round the place, so that it does not jump where a river meets the deep
 * sea. With none, the one level. */
static float fxWaterLevelAt(const Scene3dEntityState *es,
                            const OverviewMap *om, float x, float z) {
  float gx, gz, fx, fz, sum = 0.0f, weight = 0.0f;
  int x0, z0, i, j;
  if (es->seaDrop <= 0.0f) return fxWaterLevelOf(es, kindAt(om, x, z));
  gx = x - 0.5f;
  gz = z - 0.5f;
  x0 = (int)floorf(gx);
  z0 = (int)floorf(gz);
  fx = gx - (float)x0;
  fz = gz - (float)z0;
  for (i = 0; i < 2; i++) {
    for (j = 0; j < 2; j++) {
      Scene3dGroundKind kind =
          kindAt(om, (float)(x0 + i) + 0.5f, (float)(z0 + j) + 0.5f);
      float w = (i ? fx : 1.0f - fx) * (j ? fz : 1.0f - fz);
      if (!isWaterKind(kind) && kind != SCENE3D_GROUND_BOAT) continue;
      if (kind == SCENE3D_GROUND_BOAT &&
          scene3dGroundBoatOnDeepSea(om, x0 + i, z0 + j)) {
        /* As the ground builder lays it. */
        kind = SCENE3D_GROUND_DEEP_SEA;
      }
      sum += w * fxWaterLevelOf(es, kind);
      weight += w;
    }
  }
  if (weight <= 1e-4f) return fxWaterLevelOf(es, kindAt(om, x, z));
  return sum / weight;
}

#define FX_KIND_LIVE  0x80
#define FX_KIND_LOOKS 0x30 /* two bits: 0..3 looks */
#define FX_KIND_LOOK  0x10
#define FX_KIND_MASK  0x0F

Scene3dEntityState *scene3dEntityStateCreate(void) {
  Scene3dEntityState *es =
      (Scene3dEntityState *)calloc(1, sizeof(Scene3dEntityState));
  if (es != NULL) {
    es->clearSelf = -1;
    fxUsePalette(es);
  }
  return es;
}

void scene3dEntityStateDestroy(Scene3dEntityState *state) {
  if (state == NULL) return;
  scene3dMeshFree(&state->marksMesh);
  scene3dMeshFree(&state->wakeMesh);
  free(state);
}

void scene3dEntityStateSetGround(Scene3dEntityState *state,
                                 const Scene3dGroundSeen *seen) {
  fxOf(state)->ground = seen;
}

void scene3dEntitiesLeanInMatrixIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->leanInMatrix = on;
}

void scene3dEntitiesSetEffectsIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->effectsOff = !on;
}

void scene3dEntitiesSetBirdsIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->birdsOff = !on;
}

void scene3dEntitiesSetWaterBirdsIn(Scene3dEntityState *state, bool gulls,
                                    bool ducks) {
  Scene3dEntityState *es = fxOf(state);
  es->gullsHidden = !gulls;
  es->ducksHidden = !ducks;
}

void scene3dEntitiesSetWaterBirds(bool gulls, bool ducks) {
  scene3dEntitiesSetWaterBirdsIn(NULL, gulls, ducks);
}

void scene3dEntitiesSetClockIn(Scene3dEntityState *state, float seconds) {
  Scene3dEntityState *es = fxOf(state);
  if (!(seconds >= 1.0f)) seconds = 1.0f;
  if (seconds >= 2.0f * FX_CLOCK_WRAP) seconds = 2.0f * FX_CLOCK_WRAP - 1.0f;
  es->clock = seconds;
}

float scene3dEntitiesClockIn(const Scene3dEntityState *state) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  return es->clock;
}

void scene3dEntitiesSetHurtSmokeIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->hurtSmokeOff = !on;
}

void scene3dEntitiesSetHullFollowsIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->hullFollows = on;
}

void scene3dEntitiesSetTurretsIn(Scene3dEntityState *state, bool land,
                                 bool boat) {
  Scene3dEntityState *es = fxOf(state);
  es->turretLand = land;
  es->turretBoat = boat;
}

void scene3dEntitiesSetAliveOffIn(Scene3dEntityState *state, uint32_t off) {
  fxOf(state)->aliveOff = off;
}

void scene3dEntitiesSetBaseRiseIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->baseRise = on;
}

void scene3dEntitiesSetAliveOff(uint32_t off) {
  scene3dEntitiesSetAliveOffIn(NULL, off);
}

void scene3dEntitiesSetWallClockIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->wallOff = !on;
}

void scene3dEntitiesSetWallClock(bool on) {
  scene3dEntitiesSetWallClockIn(NULL, on);
}

void scene3dEntitiesSetDetailIn(Scene3dEntityState *state,
                                const Scene3dDetail *detail) {
  Scene3dEntityState *es = fxOf(state);
  if (detail != NULL) {
    es->detail = *detail;
    es->detailSet = true;
  } else {
    es->detailSet = false;
  }
}

void scene3dEntitiesSetDetail(const Scene3dDetail *detail) {
  scene3dEntitiesSetDetailIn(NULL, detail);
}

void scene3dEntitiesSetQualityIn(Scene3dEntityState *state, uint32_t quality) {
  Scene3dDetail detail;
  scene3dDetailOfQuality(quality, &detail);
  scene3dEntitiesSetDetailIn(state, &detail);
}

void scene3dEntitiesSetSwellTimeIn(Scene3dEntityState *state, float time) {
  Scene3dEntityState *es = fxOf(state);
  es->swellTold = true;
  es->swellTime = time;
}

void scene3dEntitiesSetStyleIn(Scene3dEntityState *state, uint32_t style) {
  fxOf(state)->miniature = style == SCENE3D_STYLE_MINIATURE;
}

void scene3dEntitiesSetWaterFireIn(Scene3dEntityState *state, bool on) {
  fxOf(state)->waterFire = on;
}

void scene3dEntitiesSetSwampIn(Scene3dEntityState *state, uint32_t images,
                               const uint8_t *water, int side, float repeat) {
  Scene3dEntityState *es = fxOf(state);
  uint8_t mask[sizeof es->swampWater];
  int x, z, step = 1, across = 0;
  if (water != NULL && side > 0) {
    /* Brought down to SCENE3D_ENTITY_SWAMP_SIDE across at most, each texel
       the one at its cell's corner. */
    while (side / step > SCENE3D_ENTITY_SWAMP_SIDE) step *= 2;
    across = side / step;
    for (z = 0; z < across; z++) {
      for (x = 0; x < across; x++) {
        mask[z * across + x] = water[(size_t)z * (size_t)step * (size_t)side +
                                     (size_t)x * (size_t)step];
      }
    }
  }
  if (es->swampImages == images && es->swampRepeat == repeat &&
      es->swampSide == across &&
      memcmp(es->swampWater, mask, (size_t)across * (size_t)across) == 0) {
    return;
  }
  es->swampImages = images;
  es->swampRepeat = repeat;
  es->swampSide = across;
  memcpy(es->swampWater, mask, (size_t)across * (size_t)across);
  es->swampGen++;
}

void scene3dEntitiesSetSwamp(uint32_t images, const uint8_t *water, int side,
                             float repeat) {
  scene3dEntitiesSetSwampIn(NULL, images, water, side, repeat);
}

void scene3dEntitiesSetSkinBurstsIn(Scene3dEntityState *state, bool skin) {
  fxOf(state)->skinBursts = skin;
}

void scene3dEntitiesSetLandingIn(Scene3dEntityState *state, int landing) {
  fxOf(state)->landing = (uint8_t)(landing == SCENE3D_LANDING_HOVER
                                       ? SCENE3D_LANDING_HOVER
                                       : SCENE3D_LANDING_CANOPY);
}

void scene3dEntitiesSetLanding(int landing) {
  scene3dEntitiesSetLandingIn(NULL, landing);
}

void scene3dEntitiesSetWaterIn(Scene3dEntityState *state, float seaDrop,
                               float riverBed) {
  Scene3dEntityState *es = fxOf(state);
  es->seaDrop = seaDrop > 0.0f ? seaDrop : 0.0f;
  es->riverBed = riverBed > 0.0f ? riverBed : 0.0f;
}

void scene3dEntitiesSetWater(float seaDrop, float riverBed) {
  scene3dEntitiesSetWaterIn(NULL, seaDrop, riverBed);
}

void scene3dEntitiesSetTreesIn(Scene3dEntityState *state, int slots,
                               uint32_t given, bool firs) {
  Scene3dEntityState *es = fxOf(state);
  es->treeSlots = slots;
  es->treeGiven = given;
  es->treeFirs = firs;
  es->treeTold = true;
}

/* Adds count params from `first` of one kind in one colour to the list. */
static int fxKeys(Scene3dModelKey *out, int max, int at, uint8_t kind,
                  int first, int count, const uint8_t rgba[4]) {
  int i;
  for (i = 0; i < count; i++, at++) {
    if (at < max) {
      out[at].kind = kind;
      out[at].param = (uint8_t)(first + i);
      memcpy(out[at].rgba, rgba, 4);
    }
  }
  return at;
}

int scene3dEntitiesEffectModelsIn(const Scene3dEntityState *state,
                                  uint32_t quality, Scene3dModelKey *out,
                                  int max) {
  Scene3dDetail detail;
  scene3dDetailOfQuality(quality, &detail);
  return scene3dEntitiesEffectModelsForIn(state, &detail, out, max);
}

int scene3dEntitiesEffectModelsForIn(const Scene3dEntityState *state,
                                     const Scene3dDetail *detail,
                                     Scene3dModelKey *out, int max) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  /* This state's colours, as its next build makes them. */
  FxColours col;
  fxColoursOf(es, &col);
  /* Every colour a puff is made in, and every colour bits are thrown in. */
  const uint8_t *const kPuffColours[] = {
      col.kHurtPale,  col.kHurtGrey,   col.kHurtBlack, col.kExhaust,
      col.kWake,      col.kMud,        col.kGrit,      col.kDust,
      col.kBlastSmoke, col.kHangSmoke, col.kPillSmoke, col.kPillSmokeDead,
      col.kBlastSoot, col.kGunSmoke,   col.kCraterSmoke};
  const uint8_t *const kDebrisColours[] = {col.kBrick, col.kTimber, col.kGrit,
                                           col.kChips, col.kEarth};
  const uint8_t *plain = kScene3dColourPlain;
  /* The full effects' models, and the billows of a pillbox's column. */
  bool full = detail != NULL && detail->effects >= SCENE3D_EFFECTS_FULL;
  bool column = detail != NULL &&
                detail->pillSmoke >= SCENE3D_PILL_SMOKE_COLUMN;
  int at = 0;
  size_t c;
  if (out == NULL) max = 0;
  /* What a tank leaves first: with a skin its file and its image are the
     slowest to have. */
  at = fxKeys(out, max, at, SCENE3D_MODEL_WRECK, 0, SCENE3D_WRECK_TOP + 1,
              col.kChar);
  if (full && !es->skinBursts) {
    at = fxKeys(out, max, at, SCENE3D_MODEL_EXPLOSION,
                SCENE3D_EXPLOSION_STAGES,
                SCENE3D_BLAST_PARAMS - SCENE3D_EXPLOSION_STAGES, plain);
  } else {
    at = fxKeys(out, max, at, SCENE3D_MODEL_EXPLOSION, 0,
                SCENE3D_EXPLOSION_STAGES, plain);
  }
  if (full) {
    at = fxKeys(out, max, at, SCENE3D_MODEL_SPLASH, SCENE3D_SPLASH_FULL,
                2 * SCENE3D_EXPLOSION_STAGES, plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_MUZZLE_FLASH, SCENE3D_FLASH_FULL,
                SCENE3D_MUZZLE_FLASH_STAGES, plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_FLAME, SCENE3D_FLAME_FULL,
                SCENE3D_FLAME_STAGES, plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_SPARKS, SCENE3D_EMBERS,
                SCENE3D_EMBER_PHASES, plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_SHELL, SCENE3D_SHELL_HOT, 1,
                plain);
  } else {
    at = fxKeys(out, max, at, SCENE3D_MODEL_SPLASH, 0,
                SCENE3D_EXPLOSION_STAGES, plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_MUZZLE_FLASH, 0,
                SCENE3D_MUZZLE_FLASH_STAGES, plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_FLAME, 0, SCENE3D_FLAME_STAGES,
                plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_SHELL, 0, 1, plain);
  }
  if (full && !es->skinBursts) {
    /* What a blast throws, by what it went off on (fxThrownLook) and a
       tank's (fxDrawBlasts). */
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS,
                SCENE3D_THROWN_PARAM(SCENE3D_THROWN_SOFT, 0),
                SCENE3D_EXPLOSION_STAGES, col.kEarth);
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS,
                SCENE3D_THROWN_PARAM(SCENE3D_THROWN_SOFT, 0),
                SCENE3D_EXPLOSION_STAGES, col.kGrit);
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS,
                SCENE3D_THROWN_PARAM(SCENE3D_THROWN_HARD, 0),
                SCENE3D_EXPLOSION_STAGES, col.kBrick);
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS,
                SCENE3D_THROWN_PARAM(SCENE3D_THROWN_HARD, 0),
                SCENE3D_EXPLOSION_STAGES, col.kConcrete);
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS,
                SCENE3D_THROWN_PARAM(SCENE3D_THROWN_BIG, 0),
                SCENE3D_EXPLOSION_STAGES, col.kMetal);
  }
  for (c = 0; c < sizeof kPuffColours / sizeof kPuffColours[0]; c++) {
    at = fxKeys(out, max, at, SCENE3D_MODEL_PUFF,
                full ? SCENE3D_PUFF_SOFT : 0, SCENE3D_PUFF_STAGES,
                kPuffColours[c]);
  }
  for (c = 0; c < sizeof kDebrisColours / sizeof kDebrisColours[0]; c++) {
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, 0, SCENE3D_DEBRIS_STAGES,
                kDebrisColours[c]);
  }
  at = fxKeys(out, max, at, SCENE3D_MODEL_SPARKS, 0, SCENE3D_SPARK_STAGES,
              plain);
  if (es->landing == SCENE3D_LANDING_HOVER) {
    at = fxKeys(out, max, at, SCENE3D_MODEL_BUILDER_CHUTE, SCENE3D_LANDER,
                SCENE3D_LANDER_FADES, plain);
  } else {
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, SCENE3D_CANOPY,
                SCENE3D_CANOPY_STAGES, plain);
  }
  at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, SCENE3D_PILL_CHUNK, 1,
              col.kConcrete);
  at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, 0, SCENE3D_DEBRIS_STAGES,
              col.kConcrete);
  at = fxKeys(out, max, at, SCENE3D_MODEL_RIPPLE, 0, SCENE3D_RIPPLE_PARAMS,
              plain);
  if (full) {
    /* Billows of smoke: columns off wrecks, pillboxes and badly damaged
       tanks, and a gun's smoke; and with the built-in explosion, blasts
       burning on (FxBurn): their fire, their smoke, their hearts and a big
       one's streamers. And the flash a gun throws on the ground. */
    const uint8_t *const kBillowColours[] = {col.kBlastSoot, col.kPillSmoke,
                                             col.kGunSmoke, col.kPillGunSmoke};
    const uint8_t *const kBurnColours[] = {col.kBlastSmoke, col.kBurnSmoke};
    for (c = 0; c < sizeof kBillowColours / sizeof kBillowColours[0]; c++) {
      at = fxKeys(out, max, at, SCENE3D_MODEL_PUFF, SCENE3D_PUFF_BILLOW,
                  SCENE3D_BILLOW_STAGES, kBillowColours[c]);
    }
    if (!es->skinBursts) {
      for (c = 0; c < sizeof kBurnColours / sizeof kBurnColours[0]; c++) {
        at = fxKeys(out, max, at, SCENE3D_MODEL_PUFF, SCENE3D_PUFF_FIRE,
                    SCENE3D_FIRE_STAGES, kBurnColours[c]);
        at = fxKeys(out, max, at, SCENE3D_MODEL_PUFF, SCENE3D_PUFF_FIRE_THIN,
                    SCENE3D_FIRE_STAGES, kBurnColours[c]);
        at = fxKeys(out, max, at, SCENE3D_MODEL_PUFF, SCENE3D_PUFF_BILLOW,
                    SCENE3D_BILLOW_STAGES, kBurnColours[c]);
      }
      at = fxKeys(out, max, at, SCENE3D_MODEL_EXPLOSION, SCENE3D_BLAST_HEART,
                  SCENE3D_EXPLOSION_STAGES, plain);
      at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, SCENE3D_STREAMERS,
                  SCENE3D_STREAMER_STAGES, plain);
    }
    at = fxKeys(out, max, at, SCENE3D_MODEL_MUZZLE_FLASH, SCENE3D_FLASH_GROUND,
                SCENE3D_FLASH_GROUND_STAGES, plain);
    /* Tracks' dust and clods, felled trees and the leaves they leave. */
    const uint8_t *const kUltraDust[] = {col.kRoadDust, col.kRoadPuff,
                                         col.kEarthDust, col.kFloorDust,
                                         col.kMud};
    for (c = 0; c < sizeof kUltraDust / sizeof kUltraDust[0]; c++) {
      at = fxKeys(out, max, at, SCENE3D_MODEL_PUFF, SCENE3D_PUFF_DUST,
                  SCENE3D_PUFF_STAGES, kUltraDust[c]);
    }
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, 0, SCENE3D_DEBRIS_STAGES,
                col.kMud);
    at = fxKeys(out, max, at, SCENE3D_MODEL_TREE, SCENE3D_TREE_FELLED,
                SCENE3D_FELLED_COUNT, plain);
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, SCENE3D_LEAVES,
                SCENE3D_LEAF_PHASES, col.kLeafGreen);
    at = fxKeys(out, max, at, SCENE3D_MODEL_DEBRIS, SCENE3D_LEAVES,
                SCENE3D_LEAF_PHASES, col.kLeafAutumn);
  } else if (column) {
    /* A pillbox's column without the full effects: its billows alone. */
    const uint8_t *const kColumnColours[] = {col.kBlastSoot, col.kPillSmoke};
    for (c = 0; c < sizeof kColumnColours / sizeof kColumnColours[0]; c++) {
      at = fxKeys(out, max, at, SCENE3D_MODEL_PUFF, SCENE3D_PUFF_BILLOW,
                  SCENE3D_BILLOW_STAGES, kColumnColours[c]);
    }
  }
  return at;
}

void scene3dEntitiesAdvanceIn(Scene3dEntityState *state, float dt) {
  Scene3dEntityState *es = fxOf(state);
  fxUsePalette(es);
  es->haveDt = true;
  es->gap = dt >= FX_GAP;
  es->dt = dt > 0.0f ? (dt < 0.25f ? dt : 0.25f) : 0.0f;
}

void scene3dEntitiesNoteGapIn(Scene3dEntityState *state) {
  fxOf(state)->gapNoted = true;
}

void scene3dEntitiesNoteGap(void) { scene3dEntitiesNoteGapIn(NULL); }

void scene3dEntitiesNoteSelfAliveIn(Scene3dEntityState *state, bool alive) {
  Scene3dEntityState *es = fxOf(state);
  es->selfTold = true;
  es->selfAlive = alive;
}

void scene3dEntitiesNoteSelfAlive(bool alive) {
  scene3dEntitiesNoteSelfAliveIn(NULL, alive);
}

void scene3dEntitiesSetDamageIn(Scene3dEntityState *state, const float *damage,
                                int count) {
  Scene3dEntityState *es = fxOf(state);
  int i;
  for (i = 0; i < MAX_TANKS; i++) {
    float d = (damage != NULL && i < count) ? damage[i] : SCENE3D_DAMAGE_UNKNOWN;
    bool known = d >= 0.0f;
    float now = known ? (d < 1.0f ? d : 1.0f) : 0.0f;
    /* Known before and now, gone up, and armour left: the tank was hit. A
       tank with none left has died, which its wreck shows. */
    if (known && es->hurtKnown[i] && now > es->hurt[i] + FX_HIT_RISE &&
        now < 1.0f) {
      es->tank[i].hitOwed = es->clock > 1.0f ? es->clock : 1.0f;
    }
    /* Anything that is not a number from 0 up is not known. */
    es->hurtKnown[i] = known;
    es->hurt[i] = now;
  }
}

void scene3dEntitiesSetDamage(const float *damage, int count) {
  scene3dEntitiesSetDamageIn(NULL, damage, count);
}

void scene3dEntitiesSetEyeIn(Scene3dEntityState *state, const float eye[3]) {
  Scene3dEntityState *es = fxOf(state);
  es->eyeKnown = eye != NULL && isfinite(eye[0]) && isfinite(eye[1]) &&
                 isfinite(eye[2]);
  if (es->eyeKnown) memcpy(es->eye, eye, sizeof(es->eye));
}

void scene3dEntitiesSetEye(const float eye[3]) {
  scene3dEntitiesSetEyeIn(NULL, eye);
}

float scene3dOwnSmokeCut(float distance, float share) {
  float close, most;
  if (!(distance < SCENE3D_OWN_SMOKE_CLEAR_FROM)) return 0.0f;
  close = (SCENE3D_OWN_SMOKE_CLEAR_FROM - distance) /
          (SCENE3D_OWN_SMOKE_CLEAR_FROM - SCENE3D_OWN_SMOKE_THINNEST);
  if (close > 1.0f) close = 1.0f;
  close = close * close * (3.0f - 2.0f * close);
  if (!(share > 0.0f)) share = 0.0f;
  if (share > 1.0f) share = 1.0f;
  most = SCENE3D_OWN_SMOKE_CUT_LEAST +
         (SCENE3D_OWN_SMOKE_CUT_MOST - SCENE3D_OWN_SMOKE_CUT_LEAST) * share;
  return close * most;
}

/* 0 below 0, 1 above 1, eased between. */
static float fxEase01(float v) {
  if (!(v > 0.0f)) return 0.0f;
  if (v > 1.0f) return 1.0f;
  return v * v * (3.0f - 2.0f * v);
}

float scene3dOwnSmokeAimCut(const float eye[3], const float tank[3],
                            float heading, const float puff[3], float radius) {
  float level, up, at, t, hx, hz, fx, fz, ahead, side, widen, along, across;
  if (eye == NULL || tank == NULL || puff == NULL) return 0.0f;
  level = tank[1] + SCENE3D_OWN_AIM_UP;
  up = eye[1] - level;
  at = puff[1] - level;
  /* Seen against the sky, or from no higher than a tank: nothing it hides
     is ground ahead. */
  if (!(up > 0.05f) || !(at < up * 0.98f)) return 0.0f;
  t = up / (up - at);
  hx = eye[0] + (puff[0] - eye[0]) * t - tank[0];
  hz = eye[2] + (puff[2] - eye[2]) * t - tank[2];
  fx = sinf(heading);
  fz = -cosf(heading);
  ahead = hx * fx + hz * fz;
  side = fabsf(hz * fx - hx * fz);
  widen = radius > 0.0f ? radius * t : 0.0f;
  along = fxEase01((ahead - (SCENE3D_OWN_AIM_FROM - widen - SCENE3D_OWN_AIM_SOFT)) /
                   SCENE3D_OWN_AIM_SOFT) *
          fxEase01((SCENE3D_OWN_AIM_TO + widen + SCENE3D_OWN_AIM_SOFT - ahead) /
                   SCENE3D_OWN_AIM_SOFT);
  across = fxEase01((SCENE3D_OWN_AIM_HALF + widen + SCENE3D_OWN_AIM_SOFT - side) /
                    SCENE3D_OWN_AIM_SOFT);
  if (!isfinite(along) || !isfinite(across)) return 0.0f;
  return along * across;
}

/* Takes the smoke of damaged tanks out of the air: after a pause it would
 * hang where the tanks were, not where they are. */
static void fxClearHurtSmoke(Scene3dEntityState *es) {
  int i;
  for (i = 0; i < FX_PUFFS + FX_TRACK_PUFFS; i++) {
    if (es->puff[i].hurt) es->puff[i].used = false;
  }
}

void scene3dDamageOwnTank(float damage[MAX_TANKS], int player, int armour,
                          int fullArmour) {
  int i;
  for (i = 0; i < MAX_TANKS; i++) damage[i] = SCENE3D_DAMAGE_UNKNOWN;
  if (player < 0 || player >= MAX_TANKS || fullArmour <= 0) return;
  if (armour < 0) armour = 0;
  if (armour > fullArmour) armour = fullArmour;
  damage[player] = 1.0f - (float)armour / (float)fullArmour;
}

/* Seconds by the clock on the wall, for telling a pause between builds. In
 * whole seconds, which is all the standard library has everywhere this is
 * built and is fine enough for a pause. */
static double fxWallNow(void) {
  time_t now = time(NULL);
  return now == (time_t)-1 ? 0.0 : (double)now;
}

/* A time kept from the clock, taken back with it. One that was never set, or
 * is now too old to matter, stays or becomes never. */
static void fxWrapTime(float *at) {
  *at = *at > FX_CLOCK_WRAP ? *at - FX_CLOCK_WRAP : 0.0f;
}

/* Takes the clock back before a float holds it too coarsely to count
 * frames, and with it every time kept from it. */
static void fxWrapClock(Scene3dEntityState *es) {
  int i;
  if (es->clock < 2.0f * FX_CLOCK_WRAP) return;
  es->clock -= FX_CLOCK_WRAP;
  for (i = 0; i < MAX_TANKS; i++) {
    fxWrapTime(&es->tank[i].firedAt);
    fxWrapTime(&es->tank[i].goneAt);
    fxWrapTime(&es->tank[i].rockAt);
    fxWrapTime(&es->tank[i].hitOwed);
    fxWrapTime(&es->tank[i].hitAt);
    fxWrapTime(&es->tank[i].boatAt);
  }
  for (i = 0; i < FX_BOAT_SQUARES; i++) fxWrapTime(&es->boatSquare[i].at);
  for (i = 0; i < FX_PILL_SHOTS; i++) fxWrapTime(&es->pillShot[i].at);
  for (i = 0; i < FX_FLOCKS; i++) es->flock[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_QUIETS; i++) fxWrapTime(&es->quiet[i].at);
  for (i = 0; i < AMB_DUCKS_GONE; i++) fxWrapTime(&es->duckGone[i].at);
  for (i = 0; i < FX_BANGS; i++) fxWrapTime(&es->bang[i].seenAt);
  for (i = 0; i < FX_FIRES; i++) fxWrapTime(&es->fire[i].at);
  /* What is drawn by its age only needs to stay as old as it is. */
  for (i = 0; i < FX_WRECKS; i++) es->wreck[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_TOPS; i++) {
    es->top[i].born -= FX_CLOCK_WRAP;
    es->top[i].fireAt -= FX_CLOCK_WRAP;
    es->top[i].wreckBorn -= FX_CLOCK_WRAP;
  }
  for (i = 0; i < FX_FELLED; i++) es->felled[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_LEAVES; i++) es->leaves[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_DEBRIS; i++) es->debris[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_CANOPIES; i++) es->canopy[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_LANDERS; i++) es->lander[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_CHUNKS; i++) es->chunk[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_PICKUPS; i++) es->pickup[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < SCENE3D_GROWING_MAX; i++) es->grow[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < SCENE3D_FLOODING_MAX; i++) {
    int p;
    es->flood[i].born -= FX_CLOCK_WRAP;
    es->flood[i].end -= FX_CLOCK_WRAP;
    for (p = 0; p < 9; p++) {
      if (es->flood[i].time[p] < SCENE3D_FLOOD_NEVER) {
        es->flood[i].time[p] -= FX_CLOCK_WRAP;
      }
    }
  }
  for (i = 0; i < FX_WET_SINCE; i++) es->wetSince[i].at -= FX_CLOCK_WRAP;
  es->floodRevision++;
  for (i = 0; i < FX_BUILDERS; i++) fxWrapTime(&es->builder[i].landedAt);
  for (i = 0; i < FX_RIPPLES; i++) es->ripple[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_SMOULDERS; i++) {
    es->smoulder[i].born -= FX_CLOCK_WRAP;
    es->smoulder[i].fresh -= FX_CLOCK_WRAP;
    es->smoulder[i].kicked -= FX_CLOCK_WRAP;
  }
  for (i = 0; i < FX_BLASTS; i++) es->blast[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < MAX_TANKS; i++) {
    int k;
    for (k = 0; k < FX_TRAIL_POINTS; k++) {
      es->trail[i].pt[k].born -= FX_CLOCK_WRAP;
    }
  }
  for (i = 0; i < FX_MARKS; i++) es->mark[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_SPARKS; i++) es->spark[i].born -= FX_CLOCK_WRAP;
  for (i = 0; i < FX_SITES; i++) {
    es->site[i].born -= FX_CLOCK_WRAP;
    es->site[i].puffAt -= FX_CLOCK_WRAP;
  }
  es->kindLookAt -= FX_CLOCK_WRAP;
  es->marksBuiltAt -= FX_CLOCK_WRAP;
  es->marksBriefUntil -= FX_CLOCK_WRAP;
  fxWrapTime(&es->selfWreckAt);
}

/* What one build compares with the next is forgotten, so the build after a
 * pause starts from nothing as the first build does: no tank was seen, no
 * shell was in the lists, no window is open, and no explosion is one that has
 * just gone off. What is already drawn, wrecks and marks and smoke, stays,
 * but for a damaged tank's smoke. keepSelf leaves the player's own tank as it
 * was seen. */
static void fxForget(Scene3dEntityState *es, bool keepSelf) {
  int i;
  for (i = 0; i < MAX_TANKS; i++) {
    /* The player's own tank stays seen for the build told that it has
       died, which leaves its wreck whatever the step was. */
    if (!(keepSelf && es->tank[i].seen &&
          (es->tank[i].flags & SCENE3D_ENT_SELF))) {
      es->tank[i].seen = false;
    }
    es->tank[i].goneAt = 0.0f;
    es->tank[i].firedAt = 0.0f;
    es->tank[i].rockAt = 0.0f;
    es->tank[i].hitOwed = 0.0f;
    es->tank[i].hitAt = 0.0f;
    es->tank[i].boatAt = 0.0f;
    es->tank[i].marking = false;
  }
  /* A sinking from before the stretch may not be the death now under way. */
  if (!keepSelf) es->selfSank = false;
  memset(es->boatSquare, 0, sizeof(es->boatSquare));
  memset(es->pillShot, 0, sizeof(es->pillShot));
  /* Birds in the air go with the pause, as if they had flown on while
     nobody was looking. */
  memset(es->flock, 0, sizeof(es->flock));
  /* Ducks scared off stay away: their record is kept on (duckGone). */
  /* And so does a damaged tank's smoke, which trails from where each tank
     was: what is left of it starts again from where each is now. */
  fxClearHurtSmoke(es);
  /* An explosion remembered stays remembered, as one that went off unseen:
     still in the lists at the next build it is the same explosion, which
     leaves no second mark and starts nothing. Where a fireball has been is
     kept too, so the rest of its trail is still placed as its trail. */
  for (i = 0; i < FX_BANGS; i++) es->bang[i].fresh = false;
  /* What stood under each builder is not compared across the pause, nor
     whether he was under his parachute. */
  for (i = 0; i < FX_BUILDERS; i++) {
    es->builder[i].knowsTile = false;
    es->builder[i].chute = false;
  }
  es->shellCount = 0;
  es->listedCount = 0;
  es->started = false;
  /* A barrel takes the ground as it finds it after the pause. */
  for (i = 0; i < MAX_TANKS; i++) es->gunLift[i].known = false;
}

/* Where the list places an explosion.
 *
 * A shell's explosion is listed half a square before where the shell ended
 * (shellsUpdate takes TANK_SUBTRACT off), and a mine's and the squares of a
 * tank's last blast at their square's corner: all three are a whole-square
 * sprite's corner, and the middle is half a square on.
 *
 * A tank's fireball (tkExplosionCalcScreenBullets) is listed at its own
 * middle, with nothing taken off, and it alone carries the whole low byte of
 * its position: every other explosion is kept by the game pixel, a sixteenth
 * of a square, so its two sub-square numbers are multiples of 16. An entry
 * with either one not a multiple of 16 is therefore a fireball for certain.
 *
 * That test alone misses a fireball whose every place is on a sixteenth both
 * ways, which is not rare: a step is 48 of 256 along the heading, so a tank
 * that dies on a sixteenth facing a compass point, as one does on the middle
 * of the square it started on, throws a fireball that stays on sixteenths for
 * its whole flight. Such a one is told by two things together
 * (fxIsAlignedFireball): it is in an explosion's first frame with another
 * explosion listed exactly one step from it along a row or a column, which is
 * its trail, and the last build listed nothing where it is, since a fireball
 * moves and an explosion in its first frame stays for several builds. What
 * neither test can tell is a fireball on a sixteenth before it has made its
 * first step, for that one step; and a shell that lands exactly a step along
 * a row or column from an explosion still listed is taken for one.
 *
 * The trail a fireball leaves (tkExplosionUpdate) is ordinary explosions,
 * each made at the fireball's middle a step before where it is listed next,
 * with nothing taken off either. Nothing in such an entry tells it from a
 * shell's, so that part stays a matter of place: an explosion within a step
 * of where a fireball is, or was in the last FX_FIRE_LIFE, is its trail (or
 * the fireball itself on a sixteenth) and is placed as listed. A shell that
 * lands that close to a flying fireball is drawn half a square out. */
static bool fxIsFireballEntry(uint8_t wx, uint8_t wy) {
  return (wx & 15) != 0 || (wy & 15) != 0;
}

static bool fxIsExplosionFrame(uint8_t frame) {
  return frame >= SHELL_EXPLOSION8 && frame <= SHELL_EXPLOSION1;
}

/* Whether an entry that lies on a sixteenth both ways is a fireball all the
 * same: see above. remembered is false for a build that keeps no memory,
 * which goes by the trail alone. */
static bool fxIsAlignedFireball(const Scene3dEntityState *es,
                                screenBullets list,
                                const struct screenBulletsObj *q,
                                bool remembered) {
  int x = (int)q->mx * 256 + (int)q->wx, z = (int)q->my * 256 + (int)q->wy;
  bool trail = false;
  screenBullets o;
  int i;

  if (q->frame != SHELL_EXPLOSION1) return false;
  for (o = list; o != NULL && !trail; o = o->next) {
    int dx, dz;
    if (o == q || !fxIsExplosionFrame(o->frame)) continue;
    dx = abs((int)o->mx * 256 + (int)o->wx - x);
    dz = abs((int)o->my * 256 + (int)o->wy - z);
    trail = (dx == FX_FIRE_STEP && dz == 0) || (dx == 0 && dz == FX_FIRE_STEP);
  }
  if (!trail) return false;
  for (i = 0; remembered && i < es->listedCount; i++) {
    if ((int)es->listed[i].x == x && (int)es->listed[i].z == z) return false;
  }
  return true;
}

/* A fireball is listed at (x, z): remembered as a place it has been. */
static void fxFireAt(Scene3dEntityState *es, float x, float z) {
  int i, slot = 0;
  for (i = 0; i < FX_FIRES; i++) {
    float dx = es->fire[i].x - x, dz = es->fire[i].z - z;
    if (es->fire[i].at > 0.0f && dx * dx + dz * dz <= 0.01f) {
      es->fire[i].at = es->clock;
      return;
    }
    if (es->fire[i].at < es->fire[slot].at) slot = i;
  }
  es->fire[slot].x = x;
  es->fire[slot].z = z;
  es->fire[slot].at = es->clock;
}

/* Whether an explosion listed at (x, z) lies within a step of where a
 * fireball is or has been. */
static bool fxIsFireball(Scene3dEntityState *es, float x, float z) {
  int i;
  for (i = 0; i < FX_FIRES; i++) {
    float dx = es->fire[i].x - x, dz = es->fire[i].z - z;
    if (es->fire[i].at <= 0.0f || es->clock - es->fire[i].at > FX_FIRE_LIFE) {
      es->fire[i].at = 0.0f;
      continue;
    }
    if (dx * dx + dz * dz <= FX_FIRE_NEAR * FX_FIRE_NEAR) return true;
  }
  return false;
}

void scene3dEntitiesResetIn(Scene3dEntityState *state) {
  Scene3dEntityState *es = fxOf(state);
  bool lean = es->leanInMatrix, off = es->effectsOff, wallOff = es->wallOff;
  bool birdsOff = es->birdsOff, havePoints = es->havePoints;
  bool gullsHidden = es->gullsHidden, ducksHidden = es->ducksHidden;
  bool hurtSmokeOff = es->hurtSmokeOff, hullFollows = es->hullFollows;
  bool turretLand = es->turretLand, turretBoat = es->turretBoat;
  uint32_t aliveOff = es->aliveOff;
  bool baseRise = es->baseRise;
  Scene3dFixedPoints points = es->points;
  uint32_t revision = es->marksRevision;
  bool detailSet = es->detailSet, skinBursts = es->skinBursts;
  Scene3dDetail detail = es->detail;
  bool waterFire = es->waterFire;
  uint8_t landing = es->landing;
  float seaDrop = es->seaDrop, riverBed = es->riverBed;
  bool miniature = es->miniature, treeFirs = es->treeFirs;
  bool treeTold = es->treeTold;
  uint32_t swampImages = es->swampImages, swampGen = es->swampGen;
  int swampSide = es->swampSide;
  float swampRepeat = es->swampRepeat;
  uint8_t swampWater[sizeof es->swampWater];
  int treeSlots = es->treeSlots;
  uint32_t treeGiven = es->treeGiven;
  bool havePalette = es->havePalette;
  Scene3dPalette palette = es->palette;
  const Scene3dGroundSeen *ground = es->ground;
  Scene3dMesh mesh = es->marksMesh, wakes = es->wakeMesh;
  memcpy(swampWater, es->swampWater, sizeof swampWater);
  memset(es, 0, sizeof(*es));
  es->swampImages = swampImages;
  es->swampGen = swampGen;
  es->swampSide = swampSide;
  es->swampRepeat = swampRepeat;
  memcpy(es->swampWater, swampWater, sizeof swampWater);
  es->havePoints = havePoints;
  es->points = points;
  es->leanInMatrix = lean;
  es->effectsOff = off;
  es->birdsOff = birdsOff;
  es->gullsHidden = gullsHidden;
  es->ducksHidden = ducksHidden;
  es->hurtSmokeOff = hurtSmokeOff;
  es->hullFollows = hullFollows;
  es->turretLand = turretLand;
  es->turretBoat = turretBoat;
  es->aliveOff = aliveOff;
  es->baseRise = baseRise;
  es->wallOff = wallOff;
  es->detailSet = detailSet;
  es->detail = detail;
  es->miniature = miniature;
  es->skinBursts = skinBursts;
  es->waterFire = waterFire;
  es->landing = landing;
  es->seaDrop = seaDrop;
  es->riverBed = riverBed;
  es->treeSlots = treeSlots;
  es->treeGiven = treeGiven;
  es->treeFirs = treeFirs;
  es->treeTold = treeTold;
  es->havePalette = havePalette;
  es->palette = palette;
  fxUsePalette(es);
  es->ground = ground;
  es->marksMesh = mesh;
  scene3dMeshClear(&es->marksMesh);
  es->wakeMesh = wakes;
  scene3dMeshClear(&es->wakeMesh);
  es->marksRevision = revision + 1u;
}

void scene3dEntityModelMatrixIn(const Scene3dEntityState *state,
                                const Scene3dPlacement *p, float out[16]) {
  scene3dEntityPlaceMatrixIn(state, p, out);
  if (p->anim[0] != 0.0f || p->anim[1] != 0.0f || p->anim[2] != 0.0f ||
      p->anim[3] != 0.0f) {
    scene3dMatSetAnim(out, p->anim);
  }
}

void scene3dEntityPlaceMatrixIn(const Scene3dEntityState *state,
                                const Scene3dPlacement *p, float out[16]) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  float lean[16];
  bool tank = p->kind == SCENE3D_MODEL_TANK;
  scene3dMatModel(out, p->pos[0], p->pos[1], p->pos[2], p->heading,
                  p->scale > 0.0f ? p->scale : 1.0f);
  /* A tank built already leaning must not be leaned again; nothing else is
     ever built leaning. */
  if ((es->leanInMatrix || !tank) && (p->pitch != 0.0f || p->roll != 0.0f)) {
    scene3dModelLeanMatrix(lean, p->pitch, p->roll);
    scene3dMatMul(out, out, lean);
  }
}

/* How much of the aerial's bend each piece takes, foot first: a whip bends
 * most near its tip. */
static const float kAerialShare[SCENE3D_AERIAL_PIECES] = { 0.20f, 0.34f,
                                                           0.46f };

int scene3dEntityAerialIn(const Scene3dEntityState *state,
                          const Scene3dPlacement *p,
                          Scene3dAerialPiece out[SCENE3D_AERIAL_PIECES]) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  const Scene3dFixedPoints *pts = fxPoints(es);
  bool boat = p->kind == SCENE3D_MODEL_TANK_BOAT;
  bool own = (p->flags & SCENE3D_ENT_SELF) != 0;
  float length = scene3dModelAerialPieceLength(own);
  float pitch = p->pitch, roll = p->roll;
  float m[16], turn[16];
  int k;

  if ((p->kind != SCENE3D_MODEL_TANK && !boat) ||
      (p->flags & SCENE3D_ENT_EFFECT) || !pts->aerial) {
    return 0;
  }
  /* It leans with the hull as the hull is drawn: a tank built already
     leaning is leaned by the step its param names. A boat lies level but
     for rocking as its gun fires, which is in its matrix either way. */
  if (!boat && !es->leanInMatrix) {
    scene3dModelTankLeanOfParam(p->param, &pitch, &roll);
  }
  scene3dMatModel(m, p->pos[0], p->pos[1], p->pos[2], p->heading, 1.0f);
  if (pitch != 0.0f || roll != 0.0f) {
    scene3dModelLeanMatrix(turn, pitch, roll);
    scene3dMatMul(m, m, turn);
  }
  /* Riding the swell as the vertex shader moves the hull: lifted, then
     leaned about the origin. */
  if (p->swell[0] != 0.0f || p->swell[1] != 0.0f || p->swell[2] != 0.0f) {
    scene3dMatModel(turn, 0.0f, p->swell[0], 0.0f, 0.0f, 1.0f);
    scene3dMatMul(m, m, turn);
    scene3dModelLeanMatrix(turn, p->swell[1], p->swell[2]);
    scene3dMatMul(m, m, turn);
  }
  scene3dMatModel(turn, pts->aerialX,
                  pts->aerialFoot + (boat ? pts->boatDeck : 0.0f),
                  pts->aerialZ, 0.0f, 1.0f);
  scene3dMatMul(m, m, turn);
  for (k = 0; k < SCENE3D_AERIAL_PIECES; k++) {
    /* Tip forward is nose down, and tip right is right side down. */
    scene3dModelLeanMatrix(turn, -p->aerial[0] * kAerialShare[k],
                           p->aerial[1] * kAerialShare[k]);
    scene3dMatMul(m, m, turn);
    out[k].param = (uint8_t)(k + (own ? SCENE3D_AERIAL_PIECES : 0));
    memcpy(out[k].rgba,
           k == SCENE3D_AERIAL_PIECES - 1 ? p->rgba : kScene3dColourPlain, 4);
    memcpy(out[k].model, m, sizeof m);
    scene3dMatModel(turn, 0.0f, length, 0.0f, 0.0f, 1.0f);
    scene3dMatMul(m, m, turn);
  }
  return SCENE3D_AERIAL_PIECES;
}

int scene3dEntityAerial(const Scene3dPlacement *tank,
                        Scene3dAerialPiece out[SCENE3D_AERIAL_PIECES]) {
  return scene3dEntityAerialIn(NULL, tank, out);
}

void scene3dEntityAerialFlagIn(const Scene3dEntityState *state,
                               Scene3dAerialPiece pieces[SCENE3D_AERIAL_PIECES],
                               Scene3dAerialPiece *flag) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  Scene3dAerialPiece *tip = &pieces[SCENE3D_AERIAL_PIECES - 1];
  bool own = tip->param >= SCENE3D_AERIAL_PIECES;
  float scale = fxPoints(es)->flagScale > 0.0f ? fxPoints(es)->flagScale : 1.0f;
  float at[16];
  /* Hung where the pennant's top meets the whip; the miniature look's flag
     starts under the tip's ball by itself. */
  float hang = scene3dModelAerialPieceLength(own) - SCENE3D_AERIAL_PENNANT_DROP;
  if (tip->param < SCENE3D_AERIAL_BARE) {
    tip->param = (uint8_t)(tip->param + SCENE3D_AERIAL_BARE);
  }
  memcpy(tip->rgba, kScene3dColourPlain, 4);
  flag->param = SCENE3D_AERIAL_FLAG;
  memcpy(flag->rgba, kScene3dColourPlain, 4);
  /* Turned clockwise seen from above, which swings its end, south of the
     whip, out to the west: the tank's left. */
  scene3dMatModel(at, 0.0f, hang, 0.0f, SCENE3D_AERIAL_FLAG_TURN, scale);
  scene3dMatMul(flag->model, tip->model, at);
}

void scene3dEntityAerialFlag(Scene3dAerialPiece pieces[SCENE3D_AERIAL_PIECES],
                             Scene3dAerialPiece *flag) {
  scene3dEntityAerialFlagIn(NULL, pieces, flag);
}

/* The calls with no state work on the one the process keeps. */
void scene3dEntitiesLeanInMatrix(bool on) {
  scene3dEntitiesLeanInMatrixIn(NULL, on);
}
void scene3dEntitiesSetEffects(bool on) {
  scene3dEntitiesSetEffectsIn(NULL, on);
}
void scene3dEntitiesSetQuality(uint32_t quality) {
  scene3dEntitiesSetQualityIn(NULL, quality);
}
void scene3dEntitiesSetStyle(uint32_t style) {
  scene3dEntitiesSetStyleIn(NULL, style);
}
void scene3dEntitiesSetSwellTime(float time) {
  scene3dEntitiesSetSwellTimeIn(NULL, time);
}
void scene3dEntitiesAdvance(float dt) { scene3dEntitiesAdvanceIn(NULL, dt); }
void scene3dEntitiesReset(void) { scene3dEntitiesResetIn(NULL); }
void scene3dEntityModelMatrix(const Scene3dPlacement *p, float out[16]) {
  scene3dEntityModelMatrixIn(NULL, p, out);
}
const struct Scene3dMesh *scene3dEntitiesMarks(uint32_t *revision) {
  return scene3dEntitiesMarksIn(NULL, revision);
}
const struct Scene3dMesh *scene3dEntitiesWakes(void) {
  return scene3dEntitiesWakesIn(NULL);
}
int scene3dEntitiesClearings(float (*clear)[4], int max) {
  return scene3dEntitiesClearingsIn(NULL, clear, max);
}
bool scene3dEntitiesTakeBuilt(void) { return scene3dEntitiesTakeBuiltIn(NULL); }
float scene3dEntitiesTakeShake(void) {
  return scene3dEntitiesTakeShakeIn(NULL);
}
bool scene3dEntitiesSelfWreck(float pos[3], float *age) {
  return scene3dEntitiesSelfWreckIn(NULL, pos, age);
}
int scene3dEntitiesBuild(Scene3dPlacement *out, int maxOut,
                         const screenTanks *tanks, const screenLgm *lgms,
                         const screenBullets *bullets, const OverviewMap *om,
                         const uint8_t *heights) {
  return scene3dEntitiesBuildIn(NULL, out, maxOut, tanks, lgms, bullets, om,
                                heights);
}

/* 0..1, the same run of numbers every time. */
static float fxRandom(Scene3dEntityState *es) {
  es->random = es->random * 1664525u + 1013904223u;
  return (float)((es->random >> 8) & 0xFFFFu) / 65535.0f;
}

static float fxClamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

/* The values the frames are drawn with. */
static const Scene3dDetail *fxDetail(const Scene3dEntityState *es) {
  return es->detailSet ? &es->detail
                       : &kScene3dDetailPresets[SCENE3D_PRESET_MEDIUM];
}

/* The fewest effects: no smoke from damaged tanks, no wading spray, fewer
   puffs of dust. */
static bool fxFewEffects(const Scene3dEntityState *es) {
  return fxDetail(es)->effects <= SCENE3D_EFFECTS_LOW;
}

/* The full effects: fuller explosions, fire and smoke, gun smoke, track
   dust and prints, craters filling with water, grass pushed aside. */
static bool fxFull(const Scene3dEntityState *es) {
  return fxDetail(es)->effects >= SCENE3D_EFFECTS_FULL;
}

/* A tank's aerial swaying and thrown, its hull rocking as it fires and
   shuddering when hit, and its exhaust. */
static bool fxMotion(const Scene3dEntityState *es) {
  return fxDetail(es)->motion != 0;
}

static bool fxSplashesOn(const Scene3dEntityState *es);

/* Whether a road just laid shows dark and settles, with grit rolling off
 * it: with more than the fewest effects (medium quality and up), unless the
 * skin turns it off (RoadSettle=Off). The one place that decides. */
static bool fxRoadSettleOn(const Scene3dEntityState *es) {
  return !fxFewEffects(es) && (es->aliveOff & SCENE3D_ALIVE_ROAD_SETTLE) == 0;
}

static FxPuff *fxAddPuff(Scene3dEntityState *es,
                         float x, float y, float z, float rise, float spread,
                         float life, const uint8_t rgba[4]) {
  FxPuff *p = NULL;
  int i;
  for (i = 0; i < FX_PUFFS; i++) {
    if (!es->puff[i].used) {
      p = &es->puff[i];
      break;
    }
    /* None free: the oldest goes. */
    if (p == NULL || es->puff[i].age / es->puff[i].life > p->age / p->life) {
      p = &es->puff[i];
    }
  }
  p->used = true;
  p->pos[0] = x;
  p->pos[1] = y;
  p->pos[2] = z;
  p->drift[0] = (fxRandom(es) - 0.5f) * spread;
  p->drift[1] = rise * (0.8f + 0.4f * fxRandom(es));
  p->drift[2] = (fxRandom(es) - 0.5f) * spread;
  p->heading = fxRandom(es) * TWO_PI_F;
  p->age = 0.0f;
  p->life = life * (0.85f + 0.3f * fxRandom(es));
  p->scale = 1.0f;
  memcpy(p->rgba, rgba, 4);
  p->hurt = false;
  p->dust = false;
  p->own = false;
  p->ownGun = false;
  p->share = 0.0f;
  p->thin = 0.0f;
  p->billow = false;
  p->drag = 0.0f;
  p->grow = 0.0f;
  return p;
}

/* How hurt the tank of `player` is for its smoke: 0 at SCENE3D_SMOKE_FROM
 * of damage up to 1 with no armour left, or -1 for no smoke at all (not hurt
 * enough, or nothing known). */
static float fxHurtShare(const Scene3dEntityState *es, uint8_t player) {
  float d;
  if (player >= MAX_TANKS || !es->hurtKnown[player]) return -1.0f;
  d = es->hurt[player];
  if (d < SCENE3D_SMOKE_FROM) return -1.0f;
  return fxClamp01((d - SCENE3D_SMOKE_FROM) / (1.0f - SCENE3D_SMOKE_FROM));
}

static float fxMix(float a, float b, float t) { return a + (b - a) * t; }

/* Smoke from a damaged tank's engine deck: a puff now and then, quicker the
 * more hurt it is, pushed back off the hull so a moving tank leaves a trail.
 * fx, fz is the way the tank faces; deck is how high over the placement its
 * tracks stand (a boat's deck). fresh is a tank with nothing before it to
 * go by, whose smoke starts at once. */
static void fxHurtSmoke(Scene3dEntityState *es, FxTank *t,
                        const Scene3dPlacement *p, float fx, float fz,
                        float deck, bool fresh, float dt) {
  float share = fxHurtShare(es, p->playerNum);
  float sideways, life;
  const uint8_t *shade;
  FxPuff *s;

  if (share < 0.0f || fxFewEffects(es) || es->hurtSmokeOff) {
    t->hurtIn = 0.0f;
    return;
  }
  if (fresh) t->hurtIn = 0.0f;
  t->hurtIn -= dt;
  if (t->hurtIn > 0.0f) return;
  shade = share >= FX_HURT_BLACK ? es->colours.kHurtBlack
        : share >= FX_HURT_GREY  ? es->colours.kHurtGrey
                                 : es->colours.kHurtPale;
  sideways = (fxRandom(es) - 0.5f) * 0.12f;
  life = fxMix(FX_HURT_LIFE_0, FX_HURT_LIFE_1, share);
  s = fxAddPuff(es, p->pos[0] - fx * fxPoints(es)->smokeZ - fz * sideways,
                p->pos[1] + deck + fxPoints(es)->smokeHeight,
                p->pos[2] - fz * fxPoints(es)->smokeZ + fx * sideways,
                fxMix(FX_HURT_RISE_0, FX_HURT_RISE_1, share),
                0.10f + 0.10f * share, life, shade);
  s->scale = fxMix(FX_HURT_SIZE_0, FX_HURT_SIZE_1, share) *
             (0.85f + 0.3f * fxRandom(es));
  s->drift[0] -= fx * FX_HURT_TRAIL;
  s->drift[2] -= fz * FX_HURT_TRAIL;
  s->hurt = true;
  s->own = (p->flags & SCENE3D_ENT_SELF) != 0;
  s->share = share;
  s->thin = fxMix(FX_HURT_THIN_0, FX_HURT_THIN_1, share);
  t->hurtIn = fxMix(FX_HURT_EVERY_0, FX_HURT_EVERY_1, share) *
              (0.8f + 0.4f * fxRandom(es));
  if (fxFull(es)) {
    /* Thicker, and leaning the way the wind blows. */
    s->scale *= 1.2f;
    s->drift[0] += FX_WIND_X * 0.25f;
    s->drift[2] += FX_WIND_Z * 0.25f;
    if (share >= FX_HURT_GREY) {
      /* Badly hurt, a column of billows that climbs high and widens, dark
         at its foot and paling as it goes: fewer, bigger and longer lived
         puffs. */
      s->billow = true;
      memcpy(s->rgba,
             share >= FX_HURT_BLACK ? es->colours.kBlastSoot
                                    : es->colours.kPillSmoke,
             4);
      s->life *= 2.4f;
      s->drift[1] *= 1.3f;
      s->drift[0] += FX_WIND_X * 0.15f;
      s->drift[2] += FX_WIND_Z * 0.15f;
      s->scale *= 0.55f;
      s->grow = 2.2f;
      s->thin *= 0.5f;
      t->hurtIn *= 2.4f;
    }
  }
}

/* A free slot in a list of things that happen in one place, or the oldest. */
static FxSpot *fxSpot(Scene3dEntityState *es, FxSpot *list, int count, float x,
                      float y, float z) {
  FxSpot *s = &list[0];
  int i;
  for (i = 0; i < count; i++) {
    if (!list[i].used) {
      s = &list[i];
      break;
    }
    if (list[i].born < s->born) s = &list[i];
  }
  memset(s, 0, sizeof(*s));
  s->used = true;
  s->pos[0] = x;
  s->pos[1] = y;
  s->pos[2] = z;
  s->scale = 1.0f;
  s->born = es->clock;
  return s;
}

/* Whether the water's fuller rings are made: high effects and up. */
static bool fxWaterRingsShown(const Scene3dEntityState *es) {
  return fxDetail(es)->effects >= SCENE3D_EFFECTS_HIGH;
}

/* How much a ring on the water still has to show, 0..1: what is left of its
 * life, less for a gentle one. One not yet up counts its whole life. */
static float fxRingShows(const Scene3dEntityState *es, const FxSpot *r) {
  float age = es->clock - r->born;
  float left = 1.0f - fmaxf(age, 0.0f) /
                          (r->life > 0.0f ? r->life : FX_RIPPLE_LIFE);
  return left * ((r->param & SCENE3D_RIPPLE_GENTLE) ? 0.75f : 1.0f);
}

/* A place for a ring on the water: a free one, or else the place of the
 * ring that has least left to show. The first ring of anything always
 * takes it; a lesser one (minor) only when that ring has no more than
 * 1 - FX_RING_SPARE of its life left, and is not made otherwise. So a busy
 * fight loses its gentle rings and the following rings of each set first;
 * a first ring gives way to a newer one only once FX_RIPPLES first rings
 * are showing at once. */
static FxSpot *fxRingSlot(Scene3dEntityState *es, float x, float y, float z,
                          bool minor) {
  int i, least = 0;
  float leastShows = 2.0f;
  FxSpot *r;
  for (i = 0; i < FX_RIPPLES; i++) {
    float shows;
    if (!es->ripple[i].used) {
      least = i;
      leastShows = -1.0f;
      break;
    }
    shows = fxRingShows(es, &es->ripple[i]);
    if (shows < leastShows) {
      least = i;
      leastShows = shows;
    }
  }
  if (minor && leastShows > 1.0f - FX_RING_SPARE) return NULL;
  r = &es->ripple[least];
  memset(r, 0, sizeof(*r));
  r->used = true;
  r->pos[0] = x;
  r->pos[1] = y;
  r->pos[2] = z;
  r->scale = 1.0f;
  r->born = es->clock;
  return r;
}

/* The rings round something that went off in the water at (x, y, z), y the
 * water's surface: one, `delay` seconds on, at low and medium quality;
 * a set of FX_BURST_RINGS following one another out at
 * high and ultra, `size` times a shell's. Returns how many were made. */
static int fxWaterBurst(Scene3dEntityState *es, float x, float y, float z,
                        float size, float delay) {
  static const float kAfter[FX_BURST_RINGS] = { 0.0f, 0.28f, 0.60f };
  static const float kSize[FX_BURST_RINGS] = { 1.0f, 0.80f, 0.62f };
  int rings = fxWaterRingsShown(es) ? FX_BURST_RINGS : 1, k, made = 0;
  for (k = 0; k < rings; k++) {
    FxSpot *r = fxRingSlot(es, x, y, z, k > 0);
    if (r == NULL) break;
    r->born = es->clock + delay + kAfter[k];
    r->scale = rings > 1 ? size * kSize[k] : 1.0f;
    if (k > 0) r->param = SCENE3D_RIPPLE_GENTLE;
    made++;
  }
  return made;
}

/* ---- marks on the ground ---- */

bool scene3dTrackMarksLast(uint32_t quality) {
  Scene3dDetail detail;
  scene3dDetailOfQuality(quality, &detail);
  return detail.effects >= SCENE3D_EFFECTS_HIGH;
}

int scene3dTrackMarksKept(uint32_t quality) {
  return scene3dTrackMarksLast(quality) ? FX_MARKS : FX_MARKS_BRIEF;
}

/* scene3dTrackMarkLife for a quality's values: marks last with high effects
 * and up, and a forest's floor takes them with the full effects. */
static float fxMarkLifeOf(int groundKind, const Scene3dDetail *detail) {
  bool full = detail->effects >= SCENE3D_EFFECTS_FULL;
  if (detail->effects < SCENE3D_EFFECTS_HIGH) {
    return groundKind == SCENE3D_GROUND_GRASS ||
                   groundKind == SCENE3D_GROUND_SWAMP ||
                   groundKind == SCENE3D_GROUND_RUBBLE
               ? FX_MARK_LIFE
               : 0.0f;
  }
  switch (groundKind) {
    case SCENE3D_GROUND_GRASS:
      return FX_MARK_LIFE_GRASS;
    case SCENE3D_GROUND_SWAMP:
      return FX_MARK_LIFE_SWAMP;
    case SCENE3D_GROUND_RUBBLE:
      return FX_MARK_LIFE_RUBBLE;
    case SCENE3D_GROUND_CRATER:
      return FX_MARK_LIFE_CRATER;
    case SCENE3D_GROUND_ROAD:
      return FX_MARK_LIFE_ROAD;
    case SCENE3D_GROUND_FOREST:
      /* Under the crowns the fewer effects draw, a mark would not be seen. */
      return full ? FX_MARK_LIFE_FLOOR : 0.0f;
    default:
      return 0.0f;
  }
}

float scene3dTrackMarkLife(int groundKind, uint32_t quality) {
  Scene3dDetail detail;
  scene3dDetailOfQuality(quality, &detail);
  return fxMarkLifeOf(groundKind, &detail);
}

static bool fxMarksLast(const Scene3dEntityState *es) {
  return fxDetail(es)->effects >= SCENE3D_EFFECTS_HIGH;
}

/* How many of the marks' places are used. */
static int fxMarksKept(const Scene3dEntityState *es) {
  return fxMarksLast(es) ? FX_MARKS : FX_MARKS_BRIEF;
}

/* Whether a tank leaves a track mark on a kind of ground. */
static bool fxTakesTracks(const Scene3dEntityState *es,
                          Scene3dGroundKind kind) {
  return fxMarkLifeOf((int)kind, fxDetail(es)) > 0.0f;
}

static bool fxKindTakesScorch(Scene3dGroundKind kind) {
  switch (kind) {
    case SCENE3D_GROUND_GRASS:
    case SCENE3D_GROUND_SWAMP:
    case SCENE3D_GROUND_ROAD:
    case SCENE3D_GROUND_CRATER:
    case SCENE3D_GROUND_RUBBLE:
    case SCENE3D_GROUND_FOREST:
      return true;
    default:
      return false;
  }
}

/* The slot a new mark takes: the next round the list, stepping over scorch
 * marks while there are few enough of them for tracks not to crowd out. */
static FxMark *fxNewMark(Scene3dEntityState *es, uint8_t kind) {
  FxMark *m;
  int kept = fxMarksKept(es);
  int tries, scorches = 0, i;
  for (i = 0; i < FX_MARKS; i++) {
    if (es->mark[i].kind == 2) scorches++;
  }
  /* Fewer kept than when the last was made: round the shorter list. */
  if (es->markNext >= kept) es->markNext = 0;
  for (tries = 0; tries < kept; tries++) {
    m = &es->mark[es->markNext];
    es->markNext = (es->markNext + 1) % kept;
    if (kind == 2 && scorches >= FX_SCORCH_MAX && m->kind != 2 && m->kind != 0) {
      continue; /* a scorch replaces a scorch once there are enough */
    }
    if (kind == 1 && m->kind == 2 && scorches <= FX_SCORCH_MAX) {
      continue; /* tracks leave scorch marks alone */
    }
    break;
  }
  m = &es->mark[(es->markNext + kept - 1) % kept];
  memset(m, 0, sizeof(*m));
  m->kind = kind;
  m->born = es->clock;
  m->life = FX_MARK_LIFE;
  es->marksChanged = true;
  return m;
}

/* The eight corners of a track mark, seen from above: the left strip's four
 * and then the right strip's, each counter-clockwise. */
static void fxTrackCorners(const FxMark *m, float xz[8][2]) {
  float dx = m->bx - m->ax, dz = m->bz - m->az;
  float len = sqrtf(dx * dx + dz * dz);
  float rx, rz;
  int strip;
  if (len < 1e-6f) len = 1.0f;
  rx = -dz / len;
  rz = dx / len;
  for (strip = 0; strip < 2; strip++) {
    float mid = strip == 0 ? FX_TRACK_GAUGE : -FX_TRACK_GAUGE;
    float o1 = mid + FX_TRACK_HALF, o0 = mid - FX_TRACK_HALF;
    float (*q)[2] = &xz[strip * 4];
    q[0][0] = m->ax + rx * o1;
    q[0][1] = m->az + rz * o1;
    q[1][0] = m->bx + rx * o1;
    q[1][1] = m->bz + rz * o1;
    q[2][0] = m->bx + rx * o0;
    q[2][1] = m->bz + rz * o0;
    q[3][0] = m->ax + rx * o0;
    q[3][1] = m->az + rz * o0;
  }
}

static void fxScorchRim(const FxMark *m, float xz[8][2]) {
  int i;
  for (i = 0; i < 8; i++) {
    /* An uneven outline, the same for the same mark. */
    float r = m->bx * (0.80f + 0.20f * (float)((i * 5 + (int)(m->ax * 7.0f)) % 3) *
                                  0.5f);
    float a = (float)i * (TWO_PI_F / 8.0f);
    xz[i][0] = m->ax + cosf(a) * r;
    xz[i][1] = m->az + sinf(a) * r;
  }
}

static void fxTrackMark(Scene3dEntityState *es, const uint8_t *heights,
                        const OverviewMap *om, float ax, float az, float bx,
                        float bz) {
  Scene3dGroundKind kind = kindAt(om, bx, bz);
  float xz[8][2];
  FxMark *m;
  int i;
  if (!fxTakesTracks(es, kind) || !fxTakesTracks(es, kindAt(om, ax, az))) {
    return;
  }
  m = fxNewMark(es, 1);
  m->life = fxMarkLifeOf((int)kind, fxDetail(es));
  m->brief = kind == SCENE3D_GROUND_ROAD;
  if (m->brief) es->marksBriefUntil = es->clock + m->life;
  m->ax = ax;
  m->az = az;
  m->bx = bx;
  m->bz = bz;
  memcpy(m->rgba, kind == SCENE3D_GROUND_SWAMP ? es->colours.kOnSwamp
                  : kind == SCENE3D_GROUND_ROAD ? es->colours.kPressedGrit
                  : (kind == SCENE3D_GROUND_RUBBLE ||
                     kind == SCENE3D_GROUND_CRATER) ? es->colours.kOnRubble
                                                    : es->colours.kOnGrass,
         4);
  fxTrackCorners(m, xz);
  for (i = 0; i < 8; i++) {
    m->y[i] = fxHeightAt(es, heights, xz[i][0], xz[i][1]) + FX_MARK_LIFT;
  }
}

/* The eight corners of a print at ultra quality, as fxTrackCorners gives a
 * track mark's: each strip lies under its track as the tank stood at each
 * end, so the strips bend round with it through a turn. */
static void fxTreadCorners(const FxMark *m, float xz[8][2]) {
  float rax = cosf(m->ha), raz = sinf(m->ha); /* to the tank's right */
  float rbx = cosf(m->hb), rbz = sinf(m->hb);
  int strip;
  for (strip = 0; strip < 2; strip++) {
    float mid = strip == 0 ? -FX_TRACK_GAUGE : FX_TRACK_GAUGE;
    float o1 = mid + FX_TREAD_HALF, o0 = mid - FX_TREAD_HALF;
    float (*q)[2] = &xz[strip * 4];
    q[0][0] = m->ax + rax * o1;
    q[0][1] = m->az + raz * o1;
    q[1][0] = m->bx + rbx * o1;
    q[1][1] = m->bz + rbz * o1;
    q[2][0] = m->bx + rbx * o0;
    q[2][1] = m->bz + rbz * o0;
    q[3][0] = m->ax + rax * o0;
    q[3][1] = m->az + raz * o0;
  }
}

/* A piece of print at ultra quality from (ax, az) facing ha, each track
 * having run runA, to (bx, bz) facing hb and runB. */
static void fxTreadMark(Scene3dEntityState *es, const uint8_t *heights,
                        const OverviewMap *om, float ax, float az, float ha,
                        const float runA[2], float bx, float bz, float hb,
                        const float runB[2]) {
  Scene3dGroundKind kind = kindAt(om, bx, bz);
  float xz[8][2];
  FxMark *m;
  int i;
  if (!fxTakesTracks(es, kind) || !fxTakesTracks(es, kindAt(om, ax, az))) {
    return;
  }
  m = fxNewMark(es, 1);
  m->life = fxMarkLifeOf((int)kind, fxDetail(es));
  m->brief = kind == SCENE3D_GROUND_ROAD;
  if (m->brief) es->marksBriefUntil = es->clock + m->life;
  m->rich = true;
  m->wet = kind == SCENE3D_GROUND_SWAMP;
  m->ax = ax;
  m->az = az;
  m->bx = bx;
  m->bz = bz;
  m->ha = ha;
  m->hb = hb;
  for (i = 0; i < 2; i++) {
    m->runA[i] = runA[i];
    m->runB[i] = runB[i];
  }
  memcpy(m->rgba, m->wet ? es->colours.kWet
                  : kind == SCENE3D_GROUND_FOREST ? es->colours.kPressedFloor
                  : (kind == SCENE3D_GROUND_RUBBLE ||
                     kind == SCENE3D_GROUND_CRATER ||
                     kind == SCENE3D_GROUND_ROAD) ? es->colours.kPressedGrit
                                                  : es->colours.kPressed, 4);
  fxTreadCorners(m, xz);
  for (i = 0; i < 8; i++) {
    m->y[i] = fxHeightAt(es, heights, xz[i][0], xz[i][1]) + FX_MARK_LIFT;
  }
}

/* Takes away the marks on square (mx, my), whose ground has changed under
 * them: they would hang over a new crater or lie on a new road. */
static void fxDropMarksOn(Scene3dEntityState *es, int mx, int my) {
  int i;
  for (i = 0; i < FX_MARKS; i++) {
    FxMark *m = &es->mark[i];
    float x = m->kind == 1 ? (m->ax + m->bx) * 0.5f : m->ax;
    float z = m->kind == 1 ? (m->az + m->bz) * 0.5f : m->az;
    /* A road just laid is the new ground's own mark. */
    if (m->kind == 3) continue;
    if (m->kind == 0 || (int)floorf(x) != mx || (int)floorf(z) != my) continue;
    m->kind = 0;
    es->marksChanged = true;
  }
}

static void fxScorchMark(Scene3dEntityState *es, const uint8_t *heights,
                         const OverviewMap *om, float x, float z) {
  /* A thin stain of soot, small and pale beside a crater's dark dish. */
  float xz[8][2];
  FxMark *m;
  int i;
  if (!fxKindTakesScorch(kindAt(om, x, z))) return;
  m = fxNewMark(es, 2);
  m->ax = x;
  m->az = z;
  m->bx = 0.20f + 0.07f * fxRandom(es);
  memcpy(m->rgba, es->colours.kScorch, 4);
  if (fxFull(es)) {
    /* Wider, and darker in its middle: built with a ring between. */
    m->bx *= 1.5f;
    m->rich = true;
    memcpy(m->rgba, es->colours.kScorchRich, 4);
  }
  fxScorchRim(m, xz);
  for (i = 0; i < 8; i++) {
    m->y[i] = fxHeightAt(es, heights, xz[i][0], xz[i][1]) + FX_MARK_LIFT;
  }
  m->y[8] = fxHeightAt(es, heights, x, z) + FX_MARK_LIFT * 1.5f;
}

/* Square (mx, my) has just been made into road: the dark of its new
 * surface, which fades as it settles. */
static void fxFreshRoadMark(Scene3dEntityState *es, const uint8_t *heights,
                            int mx, int my) {
  float cx = (float)mx + 0.5f, cz = (float)my + 0.5f;
  float xz[8][2];
  FxMark *m = NULL, *oldest = NULL;
  int i, fresh = 0;
  for (i = 0; i < FX_MARKS; i++) {
    FxMark *o = &es->mark[i];
    if (o->kind != 3) continue;
    fresh++;
    if (oldest == NULL || o->born < oldest->born) oldest = o;
    /* The same square laid again starts over. */
    if ((int)floorf(o->ax) == mx && (int)floorf(o->az) == my) m = o;
  }
  if (m == NULL && fresh >= FX_FRESH_MOST) m = oldest;
  if (m != NULL) {
    memset(m, 0, sizeof(*m));
    m->kind = 3;
    m->born = es->clock;
    es->marksChanged = true;
  } else {
    m = fxNewMark(es, 3);
  }
  m->rich = true;
  m->ax = cx;
  m->az = cz;
  m->bx = FX_FRESH_HALF;
  memcpy(m->rgba, es->colours.kRoadFresh, 4);
  fxScorchRim(m, xz);
  for (i = 0; i < 8; i++) {
    m->y[i] = fxHeightAt(es, heights, xz[i][0], xz[i][1]) + FX_MARK_LIFT * 2.0f;
  }
  m->y[8] = fxHeightAt(es, heights, cx, cz) + FX_MARK_LIFT * 2.5f;
}

int scene3dEntitiesFreshRoadsIn(const Scene3dEntityState *state) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int i, n = 0;
  for (i = 0; i < FX_MARKS; i++) {
    if (es->mark[i].kind == 3 &&
        es->clock - es->mark[i].born < FX_FRESH_LIFE) {
      n++;
    }
  }
  return n;
}

static void fxMarkVert(Scene3dMesh *mesh, float x, float y, float z,
                       const uint8_t rgb[4], int alpha) {
  Scene3dVertex *v = &mesh->verts[mesh->vertCount++];
  v->pos[0] = x;
  v->pos[1] = y;
  v->pos[2] = z;
  v->normal[0] = 0.0f;
  v->normal[1] = 1.0f;
  v->normal[2] = 0.0f;
  v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
  v->tag[0] = SCENE3D_TAG_NONE;
  v->tag[1] = 0.0f;
  v->rgba[0] = rgb[0];
  v->rgba[1] = rgb[1];
  v->rgba[2] = rgb[2];
  /* Never 255, which would make the triangle solid. */
  v->rgba[3] = (uint8_t)(alpha > 254 ? 254 : alpha < 0 ? 0 : alpha);
}

/* At ultra quality the marks' mesh is made again at most this often, in
 * seconds, and is padded out to FX_MARKS_VERTS vertices and
 * FX_MARKS_INDICES indices, or once it holds more to FX_MARKS_MOST and
 * FX_MARKS_INDICES_MOST, with triangles that cover nothing.
 * The drawer makes the buffers it is drawn from once for the most
 * the mesh can have (scene3dEntitiesMarksMostIn), not again as the prints add
 * up. FX_MARKS_MOST vertices fit the drawer's kept transfer buffer
 * (SCENE3D_TRANSFER_KEEP, 512 KB, in scene3d_gpu.c), and no more is ever
 * made at ultra: past it the oldest prints' bars are left out. */
#define FX_MARKS_AGAIN        0.1f
#define FX_MARKS_VERTS        8192u
#define FX_MARKS_INDICES      12288u
#define FX_MARKS_MOST         11904u
#define FX_MARKS_INDICES_MOST 18432u

/* The most one mark puts in the mesh: a road just laid, at any quality, and
 * a scorch made at ultra quality (FX_MARK_RICH_*, the most indices for each
 * vertex of anything in the mesh); and a scorch made below ultra
 * (FX_MARK_PLAIN_*), more than a track mark below ultra takes. Prints are
 * made only at ultra, where FX_MARKS_MOST holds the mesh. */
#define FX_MARK_RICH_VERTS     17u
#define FX_MARK_RICH_INDICES   72u
#define FX_MARK_PLAIN_VERTS    9u
#define FX_MARK_PLAIN_INDICES  24u

void scene3dMarksMeshMost(int effects, uint32_t *verts, uint32_t *indices) {
  uint32_t v, n;
  if (effects >= SCENE3D_EFFECTS_FULL) {
    /* No mark has more indices for each vertex than a rich one. */
    v = FX_MARKS_MOST;
    n = (FX_MARKS_MOST * FX_MARK_RICH_INDICES + FX_MARK_RICH_VERTS - 1u) /
        FX_MARK_RICH_VERTS;
    if (n < FX_MARKS_INDICES_MOST) n = FX_MARKS_INDICES_MOST;
  } else {
    /* Every place kept a scorch, but for the few roads just laid. */
    uint32_t kept = effects >= SCENE3D_EFFECTS_HIGH ? FX_MARKS : FX_MARKS_BRIEF;
    v = FX_FRESH_MOST * FX_MARK_RICH_VERTS +
        (kept - FX_FRESH_MOST) * FX_MARK_PLAIN_VERTS;
    n = FX_FRESH_MOST * FX_MARK_RICH_INDICES +
        (kept - FX_FRESH_MOST) * FX_MARK_PLAIN_INDICES;
  }
  if (verts != NULL) *verts = v;
  if (indices != NULL) *indices = n;
}

void scene3dEntitiesMarksMostIn(const Scene3dEntityState *state,
                                uint32_t *verts, uint32_t *indices) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  if (verts != NULL) *verts = es->marksMostVerts;
  if (indices != NULL) *indices = es->marksMostIndices;
}

static void fxPadMarks(Scene3dMesh *mesh) {
  uint32_t verts, indices;
  if (mesh->vertCount == 0) return;
  verts = mesh->vertCount <= FX_MARKS_VERTS ? FX_MARKS_VERTS : FX_MARKS_MOST;
  indices = mesh->indexCount <= FX_MARKS_INDICES ? FX_MARKS_INDICES
                                                 : FX_MARKS_INDICES_MOST;
  if (mesh->vertCount > verts || mesh->indexCount > indices) return;
  if (!scene3dMeshReserve(mesh, verts - mesh->vertCount,
                          indices - mesh->indexCount)) {
    return;
  }
  /* Where the first vertex is, clear, so the mesh's box is not made any
     bigger. */
  while (mesh->vertCount < verts) {
    mesh->verts[mesh->vertCount] = mesh->verts[0];
    mesh->verts[mesh->vertCount].rgba[3] = 0;
    mesh->vertCount++;
  }
  while (mesh->indexCount < indices) {
    mesh->indices[mesh->indexCount++] = 0u;
  }
}

/* The most bars a strip of print has in one piece. */
#define FX_TREAD_BARS 8

/* A point a part `along` the way from a print's start to its end, on the
 * edge from corner a to corner b, and the ground's height there. */
static void fxTreadPoint(const FxMark *m, const float xz[8][2], int a, int b,
                         float along, float out[3]) {
  out[0] = xz[a][0] + (xz[b][0] - xz[a][0]) * along;
  out[1] = m->y[a] + (m->y[b] - m->y[a]) * along;
  out[2] = xz[a][1] + (xz[b][1] - xz[a][1]) * along;
}

static uint32_t fxHash(uint32_t a, uint32_t b, uint32_t c);
static float fxHashUnit(uint32_t h, int shift);

/* Adds a strip of print between two parts of the way along it, soft at its
 * sides: a quad from each edge, where it is faint, to its middle line, where
 * it is alpha. inset takes each edge that part of the way in towards the
 * middle. */
static void fxTreadSoftQuad(Scene3dMesh *mesh, const FxMark *m,
                            const float xz[8][2], int strip, float f0,
                            float f1, float inset, float lift,
                            const uint8_t rgb[4], int alpha) {
  static const int kCorner[2][4] = { { 0, 1, 2, 3 }, { 4, 5, 6, 7 } };
  const int *q = kCorner[strip];
  float outer[2][3], inner[2][3], mid[2][3];
  uint32_t base = mesh->vertCount;
  int k, c;
  fxTreadPoint(m, xz, q[0], q[1], f0, outer[0]);
  fxTreadPoint(m, xz, q[0], q[1], f1, outer[1]);
  fxTreadPoint(m, xz, q[3], q[2], f0, inner[0]);
  fxTreadPoint(m, xz, q[3], q[2], f1, inner[1]);
  for (k = 0; k < 2; k++) {
    for (c = 0; c < 3; c++) {
      mid[k][c] = (outer[k][c] + inner[k][c]) * 0.5f;
      outer[k][c] += (mid[k][c] - outer[k][c]) * inset;
      inner[k][c] += (mid[k][c] - inner[k][c]) * inset;
    }
  }
  /* Outer edge, middle line and inner edge, each at the start then the
     end. */
  fxMarkVert(mesh, outer[0][0], outer[0][1] + lift, outer[0][2], rgb, alpha / 4);
  fxMarkVert(mesh, outer[1][0], outer[1][1] + lift, outer[1][2], rgb, alpha / 4);
  fxMarkVert(mesh, mid[0][0], mid[0][1] + lift, mid[0][2], rgb, alpha);
  fxMarkVert(mesh, mid[1][0], mid[1][1] + lift, mid[1][2], rgb, alpha);
  fxMarkVert(mesh, inner[0][0], inner[0][1] + lift, inner[0][2], rgb, alpha / 4);
  fxMarkVert(mesh, inner[1][0], inner[1][1] + lift, inner[1][2], rgb, alpha / 4);
  mesh->indices[mesh->indexCount++] = base;
  mesh->indices[mesh->indexCount++] = base + 1u;
  mesh->indices[mesh->indexCount++] = base + 3u;
  mesh->indices[mesh->indexCount++] = base;
  mesh->indices[mesh->indexCount++] = base + 3u;
  mesh->indices[mesh->indexCount++] = base + 2u;
  mesh->indices[mesh->indexCount++] = base + 2u;
  mesh->indices[mesh->indexCount++] = base + 3u;
  mesh->indices[mesh->indexCount++] = base + 5u;
  mesh->indices[mesh->indexCount++] = base + 2u;
  mesh->indices[mesh->indexCount++] = base + 5u;
  mesh->indices[mesh->indexCount++] = base + 4u;
}

/* The vertices and indices of one piece of print. */
#define FX_TREAD_PIECE_VERTS   (2u * 6u * (1u + FX_TREAD_BARS))
#define FX_TREAD_PIECE_INDICES (2u * 12u * (1u + FX_TREAD_BARS))
/* Seconds over which a new piece of print darkens into the ground. */
#define FX_TREAD_SETTLE 0.6f

/* One piece of print at ultra quality, aged `age` seconds: each strip of
 * pressed earth soft at its sides (`bars` false), or over it, faintly, where
 * each of its track's links was laid, a softer bar no wider than the strip's
 * middle, some links leaving almost none, so the pattern breaks up (`bars`
 * true). The bars fade before the strip does. A new piece darkens in over
 * FX_TREAD_SETTLE, so the print fades in at its newest end. In swamp the
 * strips are filled with dark water and the bars hardly show. The strips of
 * every print are made before any bars, and the bars newest print first, so
 * that when the mesh is full it is the oldest prints' bars that are left
 * out. */
static bool fxTreadPiece(Scene3dMesh *mesh, const FxMark *m, int alpha,
                         float age, bool bars) {
  float xz[8][2];
  float settle = fxClamp01(age / FX_TREAD_SETTLE);
  float crisp = fxClamp01(1.0f - age / (FX_TREAD_LIFE * 0.55f));
  uint32_t verts = bars ? FX_TREAD_PIECE_VERTS - 12u : 12u;
  uint32_t indices = bars ? FX_TREAD_PIECE_INDICES - 24u : 24u;
  int strip;
  if (bars && crisp <= 0.0f) return true;
  /* Past what the drawer's buffers are kept for, it is left out. */
  if (mesh->vertCount + verts > FX_MARKS_MOST) {
    return true;
  }
  if (!scene3dMeshReserve(mesh, verts, indices)) {
    return false;
  }
  alpha = (int)((float)alpha * settle * (2.0f - settle));
  fxTreadCorners(m, xz);
  for (strip = 0; strip < 2; strip++) {
    float r0 = m->runA[strip], r1 = m->runB[strip], d = r1 - r0, lo, hi;
    float bar;
    int k, made = 0;
    if (!bars) {
      fxTreadSoftQuad(mesh, m, xz, strip, 0.0f, 1.0f, 0.0f, 0.0f, m->rgba,
                      m->wet ? alpha : (alpha * 9) / 10);
      continue;
    }
    /* The runs are kept within 64 links: the shorter way between them. */
    if (d > 32.0f) d -= 64.0f;
    if (d < -32.0f) d += 64.0f;
    if (fabsf(d) < 0.05f) continue;
    lo = d > 0.0f ? r0 : r0 + d;
    hi = d > 0.0f ? r0 + d : r0;
    bar = FX_TREAD_BAR / fabsf(d);
    for (k = (int)ceilf(lo); (float)k <= hi && made < FX_TREAD_BARS;
         k++, made++) {
      /* Each link its own by a hash of which it is, so a bar cut in two
         by the end of a piece is the same in both. */
      uint32_t h = fxHash((uint32_t)(k & 63), (uint32_t)strip, 7919u);
      float own = fxHashUnit(h, 0);
      float f0 = ((float)k - r0) / d, f1;
      int barAlpha;
      if (own < 0.22f) continue;
      if (d < 0.0f) f0 -= bar;
      f1 = f0 + bar * (0.65f + 0.35f * fxHashUnit(h, 8));
      if (f0 < 0.0f) f0 = 0.0f;
      if (f1 > 1.0f) f1 = 1.0f;
      if (f1 <= f0) continue;
      barAlpha = (int)((float)alpha * (m->wet ? 0.15f : 0.60f) * own * crisp);
      if (barAlpha < 2) continue;
      fxTreadSoftQuad(mesh, m, xz, strip, f0, f1,
                      0.15f + 0.25f * fxHashUnit(h, 16), 0.002f, m->rgba,
                      barAlpha);
    }
  }
  return true;
}

/* How long a mark lasts, in seconds: a road just laid and a scorch by their
 * kinds, and a track mark as long as its ground holds it (set when it was
 * made). */
static float fxMarkLife(const FxMark *m) {
  return m->kind == 3   ? FX_FRESH_LIFE
         : m->kind == 2 ? FX_SCORCH_LIFE
                        : m->life;
}

/* How much of itself a mark aged `age` shows, 0..1: whole for the first
 * half of its life and then fading away, or fading from the first where it
 * is brief; and, with lasting marks, a track mark among the
 * SCENE3D_TRACK_MARKS_GOING whose places the next new marks take fades
 * towards the one that goes next. `slot` is where it is in the list. */
static float fxMarkShows(const Scene3dEntityState *es, const FxMark *m,
                         int slot, float age) {
  float life = fxMarkLife(m);
  float fade;
  if (m->kind == 0 || age >= life) return 0.0f;
  fade = m->brief ? fxClamp01((life - age) / life)
                  : fxClamp01((life - age) / (life * 0.5f));
  /* A road just laid settles all the way through, fastest at first. */
  if (m->kind == 3) fade = (1.0f - age / life) * (1.0f - age / life);
  if (m->kind == 1 && fxMarksLast(es)) {
    int kept = fxMarksKept(es);
    int next = es->markNext < kept ? es->markNext : 0;
    int ahead = slot - next;
    if (ahead < 0) ahead += kept;
    if (slot < kept && ahead < SCENE3D_TRACK_MARKS_GOING) {
      fade *= (float)(ahead + 1) / (float)(SCENE3D_TRACK_MARKS_GOING + 1);
    }
  }
  return fade;
}

int scene3dEntitiesTrackMarksIn(const Scene3dEntityState *state) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int i, n = 0;
  for (i = 0; i < FX_MARKS; i++) {
    if (es->mark[i].kind == 1 &&
        es->clock - es->mark[i].born < es->mark[i].life) {
      n++;
    }
  }
  return n;
}

float scene3dEntitiesTrackMarkShowsIn(const Scene3dEntityState *state,
                                      int back) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int kept = fxMarksKept(es);
  int next = es->markNext < kept ? es->markNext : 0;
  int slot, seen = 0, k;
  /* Back round the list from the newest, counting track marks. */
  for (k = 1; k <= kept; k++) {
    slot = (next - k + kept) % kept;
    if (es->mark[slot].kind != 1) continue;
    if (seen++ == back) {
      return fxMarkShows(es, &es->mark[slot], slot,
                         es->clock - es->mark[slot].born);
    }
  }
  return 0.0f;
}

/* Makes the marks' mesh again: when one has been added, and every so often
 * so that old ones fade. */
static void fxBuildMarks(Scene3dEntityState *es) {
  Scene3dMesh *mesh = &es->marksMesh;
  int i, k;
  /* A road just laid fades in a few seconds, not a minute: while there is
     one the mesh is made again as often as with the full effects. So it is
     while dust on a road fades. */
  for (i = 0; i < FX_MARKS && !es->marksChanged; i++) {
    if (es->mark[i].kind == 3 &&
        es->clock - es->marksBuiltAt >= FX_MARKS_AGAIN) {
      es->marksChanged = true;
    }
  }
  if (!es->marksChanged &&
      es->clock - es->marksBuiltAt <
          (es->clock < es->marksBriefUntil ? FX_MARKS_AGAIN : 1.0f)) {
    return;
  }
  /* At ultra quality prints come many to a second: the mesh is made again
     at most every FX_MARKS_AGAIN. */
  if (fxFull(es) && es->clock - es->marksBuiltAt < FX_MARKS_AGAIN &&
      es->clock >= es->marksBuiltAt) {
    return;
  }
  es->marksChanged = false;
  es->marksBuiltAt = es->clock;
  es->marksRevision++;
  scene3dMeshClear(mesh);
  /* The most the mesh can have: by the quality's effects, and while marks
     made at a higher one are still there (after the quality is lowered),
     by that one's. */
  {
    int effects = fxDetail(es)->effects;
    for (i = 0; i < FX_MARKS && effects < SCENE3D_EFFECTS_FULL; i++) {
      const FxMark *m = &es->mark[i];
      if (m->kind == 0 || es->clock - m->born >= fxMarkLife(m)) continue;
      if (m->rich && m->kind != 3) {
        effects = SCENE3D_EFFECTS_FULL;
      } else if (i >= FX_MARKS_BRIEF && effects < SCENE3D_EFFECTS_HIGH) {
        effects = SCENE3D_EFFECTS_HIGH;
      }
    }
    scene3dMarksMeshMost(effects, &es->marksMostVerts, &es->marksMostIndices);
  }
  for (i = 0; i < FX_MARKS; i++) {
    FxMark *m = &es->mark[i];
    float age, fade, life, xz[8][2];
    uint32_t base;
    int alpha;
    if (m->kind == 0) continue;
    age = es->clock - m->born;
    life = fxMarkLife(m);
    if (age >= life) {
      m->kind = 0;
      continue;
    }
    fade = fxMarkShows(es, m, i, age);
    alpha = (int)((float)m->rgba[3] * fade);
    if (m->kind == 1 && m->rich) {
      if (!fxTreadPiece(mesh, m, alpha, age, false)) return;
      continue;
    }
    if (fxFull(es) && mesh->vertCount + 17u > FX_MARKS_MOST) continue;
    if (!scene3dMeshReserve(mesh, 17, 72)) return;
    base = mesh->vertCount;
    if (m->kind == 1) {
      fxTrackCorners(m, xz);
      for (k = 0; k < 8; k++) {
        fxMarkVert(mesh, xz[k][0], m->y[k], xz[k][1], m->rgba, alpha);
      }
      for (k = 0; k < 2; k++) {
        uint32_t q = base + (uint32_t)k * 4u;
        mesh->indices[mesh->indexCount++] = q;
        mesh->indices[mesh->indexCount++] = q + 1u;
        mesh->indices[mesh->indexCount++] = q + 2u;
        mesh->indices[mesh->indexCount++] = q;
        mesh->indices[mesh->indexCount++] = q + 2u;
        mesh->indices[mesh->indexCount++] = q + 3u;
      }
    } else if (m->rich) {
      /* The rim clear, a ring part way in nearly as dark as the middle, so
         the stain is dark across most of it and soft at its edge. */
      fxScorchRim(m, xz);
      for (k = 0; k < 8; k++) {
        fxMarkVert(mesh, xz[k][0], m->y[k], xz[k][1], m->rgba, 0);
      }
      for (k = 0; k < 8; k++) {
        fxMarkVert(mesh, m->ax + (xz[k][0] - m->ax) * 0.55f,
                   m->y[8] + (m->y[k] - m->y[8]) * 0.55f,
                   m->az + (xz[k][1] - m->az) * 0.55f, m->rgba,
                   (alpha * 3) / 4);
      }
      fxMarkVert(mesh, m->ax, m->y[8], m->az, m->rgba, alpha);
      for (k = 0; k < 8; k++) {
        uint32_t a = (uint32_t)k, b = (uint32_t)((k + 1) % 8);
        mesh->indices[mesh->indexCount++] = base + 16u;
        mesh->indices[mesh->indexCount++] = base + 8u + b;
        mesh->indices[mesh->indexCount++] = base + 8u + a;
        mesh->indices[mesh->indexCount++] = base + 8u + a;
        mesh->indices[mesh->indexCount++] = base + 8u + b;
        mesh->indices[mesh->indexCount++] = base + b;
        mesh->indices[mesh->indexCount++] = base + 8u + a;
        mesh->indices[mesh->indexCount++] = base + b;
        mesh->indices[mesh->indexCount++] = base + a;
      }
    } else {
      fxScorchRim(m, xz);
      for (k = 0; k < 8; k++) {
        fxMarkVert(mesh, xz[k][0], m->y[k], xz[k][1], m->rgba, 0);
      }
      fxMarkVert(mesh, m->ax, m->y[8], m->az, m->rgba, alpha);
      for (k = 0; k < 8; k++) {
        mesh->indices[mesh->indexCount++] = base + 8u;
        mesh->indices[mesh->indexCount++] = base + (uint32_t)((k + 1) % 8);
        mesh->indices[mesh->indexCount++] = base + (uint32_t)k;
      }
    }
  }
  /* The prints' bars over their strips, the newest print's first. */
  for (k = 1; k <= FX_MARKS; k++) {
    int slot = (es->markNext - k + 2 * FX_MARKS) % FX_MARKS;
    const FxMark *m = &es->mark[slot];
    float age = es->clock - m->born;
    if (m->kind != 1 || !m->rich) continue;
    if (!fxTreadPiece(mesh, m,
                      (int)((float)m->rgba[3] * fxMarkShows(es, m, slot, age)),
                      age, true)) {
      return;
    }
  }
  if (fxFull(es)) fxPadMarks(mesh);
}

const struct Scene3dMesh *scene3dEntitiesMarksIn(
    const Scene3dEntityState *state, uint32_t *revision) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  if (revision != NULL) *revision = es->marksRevision;
  return es->marksMesh.indexCount > 0 ? &es->marksMesh : NULL;
}

const struct Scene3dMesh *scene3dEntitiesWakesIn(
    const Scene3dEntityState *state) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  return es->wakeMesh.indexCount > 0 ? &es->wakeMesh : NULL;
}

/* ---- wakes ---- */

/* A tank's stern is at (x, y, z), y the water's surface, pushing through the
 * water as the rest says: where its wake starts now, and a new place along
 * it once the stern has gone far enough from the last. */
static void fxTrailNote(Scene3dEntityState *es, FxTrail *w, float x, float y,
                        float z, float life, float push, float beam,
                        float pace) {
  FxTrailPoint *pt;
  w->live = true;
  w->head.x = x;
  w->head.y = y;
  w->head.z = z;
  w->head.born = es->clock;
  w->head.life = life;
  w->head.push = push;
  w->head.beam = beam;
  w->head.pace = pace;
  w->head.seed = 0.5f;
  if (push < 0.02f) return;
  if (w->count > 0) {
    const FxTrailPoint *last =
        &w->pt[(w->next + FX_TRAIL_POINTS - 1) % FX_TRAIL_POINTS];
    float dx = x - last->x, dz = z - last->z;
    if (dx * dx + dz * dz < FX_TRAIL_EVERY * FX_TRAIL_EVERY &&
        es->clock - last->born < life) {
      return;
    }
  }
  pt = &w->pt[w->next];
  *pt = w->head;
  pt->seed = fxRandom(es);
  w->next = (w->next + 1) % FX_TRAIL_POINTS;
  if (w->count < FX_TRAIL_POINTS) w->count++;
}

/* Across the wake, from its left edge to its right: the outer edge of the
 * left arm of the V, its crest, its inner edge, the middle, and the same on
 * the right. */
#define FX_WAKE_ACROSS 7

/* Adds one tank's wake to the mesh: a band along where its stern has been,
 * each arm of the V bright where it starts and spreading, breaking up and
 * fading as it ages, with churned water between them that fades sooner. */
static void fxWakeTrail(Scene3dEntityState *es, FxTrail *w, Scene3dMesh *mesh) {
  FxTrailPoint at[FX_TRAIL_POINTS + 1];
  float side[FX_TRAIL_POINTS + 1][2];
  int n = 0, i, j, k;

  if (w->live) at[n++] = w->head;
  for (k = 0; k < w->count; k++) {
    const FxTrailPoint *pt =
        &w->pt[(w->next + FX_TRAIL_POINTS - 1 - k) % FX_TRAIL_POINTS];
    float age = es->clock - pt->born;
    if (n > 0) {
      float dx = pt->x - at[n - 1].x, dz = pt->z - at[n - 1].z;
      /* The stern standing on the newest place: one is enough. */
      if (dx * dx + dz * dz < 0.02f * 0.02f) continue;
    }
    at[n++] = *pt;
    /* The first place whose water has settled ends the wake. */
    if (age >= pt->life) break;
  }
  if (n < 2) {
    if (!w->live) w->count = 0;
    return;
  }
  /* Places older than the last one used are of no more use. */
  if (k < w->count) w->count = k + 1;
  if (!scene3dMeshReserve(mesh, (uint32_t)(n * FX_WAKE_ACROSS),
                          (uint32_t)((n - 1) * (FX_WAKE_ACROSS - 1) * 6))) {
    return;
  }

  /* The way across the wake at each place, square to the way the stern went
   * through it, so that the wake bends where the tank turned. */
  for (i = 0; i < n; i++) {
    int a = i > 0 ? i - 1 : i, b = i + 1 < n ? i + 1 : i;
    float dx = at[a].x - at[b].x, dz = at[a].z - at[b].z;
    float len = sqrtf(dx * dx + dz * dz);
    if (len < 1e-4f) {
      side[i][0] = i > 0 ? side[i - 1][0] : 1.0f;
      side[i][1] = i > 0 ? side[i - 1][1] : 0.0f;
      continue;
    }
    side[i][0] = -dz / len;
    side[i][1] = dx / len;
  }

  for (i = 0; i < n; i++) {
    const FxTrailPoint *pt = &at[i];
    float age = es->clock - pt->born;
    float u = fxClamp01(age / (pt->life > 0.0f ? pt->life : 1.0f));
    float g = pt->push * powf(1.0f - u, 1.4f) * (0.85f + 0.3f * pt->seed);
    float churn = pt->push * powf(1.0f - u, 3.0f);
    float arm = pt->beam + FX_TRAIL_SPREAD * pt->pace * age +
                (pt->seed - 0.5f) * 0.12f * u;
    float half = 0.10f + 0.12f * u;
    float off[FX_WAKE_ACROSS], amount[FX_WAKE_ACROSS], broken[FX_WAKE_ACROSS];
    /* The last places of a full list fade out, so a wake longer than the
       list ends softly. */
    if (w->count == FX_TRAIL_POINTS && n - 1 - i < 4) {
      float keep = (float)(n - 1 - i) / 4.0f;
      g *= keep;
      churn *= keep;
    }
    if (half > arm * 0.7f) half = arm * 0.7f;
    off[0] = -(arm + half);
    off[1] = -arm;
    off[2] = -(arm - half);
    off[3] = 0.0f;
    off[4] = arm - half;
    off[5] = arm;
    off[6] = arm + half;
    amount[0] = amount[6] = 0.0f;
    amount[1] = amount[5] = 0.95f * g;
    amount[2] = amount[4] = 0.30f * churn + 0.12f * g;
    amount[3] = 0.70f * churn + 0.06f * g;
    broken[0] = broken[1] = broken[5] = broken[6] = 0.35f + 0.60f * u;
    broken[2] = broken[4] = 0.45f + 0.55f * u;
    broken[3] = 0.30f + 0.65f * u;
    for (j = 0; j < FX_WAKE_ACROSS; j++) {
      Scene3dVertex *v = &mesh->verts[mesh->vertCount++];
      int alpha = (int)(amount[j] * 254.0f + 0.5f);
      v->pos[0] = pt->x + side[i][0] * off[j];
      v->pos[1] = pt->y + 0.008f;
      v->pos[2] = pt->z + side[i][1] * off[j];
      v->normal[0] = 0.0f;
      v->normal[1] = 1.0f;
      v->normal[2] = 0.0f;
      v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
      v->tag[0] = SCENE3D_MATERIAL_FOAM;
      v->tag[1] = broken[j];
      v->rgba[0] = es->colours.kFoam[0];
      v->rgba[1] = es->colours.kFoam[1];
      v->rgba[2] = es->colours.kFoam[2];
      v->rgba[3] = (uint8_t)(alpha > 254 ? 254 : alpha < 0 ? 0 : alpha);
    }
  }
  for (i = 0; i + 1 < n; i++) {
    uint32_t a = mesh->vertCount - (uint32_t)((n - i) * FX_WAKE_ACROSS);
    uint32_t b = a + FX_WAKE_ACROSS;
    for (j = 0; j + 1 < FX_WAKE_ACROSS; j++) {
      uint32_t q[4];
      const float *p0, *p1, *p2;
      float up;
      q[0] = a + (uint32_t)j;
      q[1] = a + (uint32_t)j + 1u;
      q[2] = b + (uint32_t)j + 1u;
      q[3] = b + (uint32_t)j;
      /* Wound to face up whichever way the wake runs. */
      p0 = mesh->verts[q[0]].pos;
      p1 = mesh->verts[q[1]].pos;
      p2 = mesh->verts[q[2]].pos;
      up = (p1[2] - p0[2]) * (p2[0] - p0[0]) -
           (p1[0] - p0[0]) * (p2[2] - p0[2]);
      if (up < 0.0f) {
        uint32_t swap = q[1];
        q[1] = q[3];
        q[3] = swap;
      }
      mesh->indices[mesh->indexCount++] = q[0];
      mesh->indices[mesh->indexCount++] = q[1];
      mesh->indices[mesh->indexCount++] = q[2];
      mesh->indices[mesh->indexCount++] = q[0];
      mesh->indices[mesh->indexCount++] = q[2];
      mesh->indices[mesh->indexCount++] = q[3];
    }
  }
}

/* Makes the wakes' mesh again from every tank's trail. */
static void fxBuildWakes(Scene3dEntityState *es) {
  int i;
  scene3dMeshClear(&es->wakeMesh);
  for (i = 0; i < MAX_TANKS; i++) {
    if (es->trail[i].count > 0 || es->trail[i].live) {
      fxWakeTrail(es, &es->trail[i], &es->wakeMesh);
    }
  }
}

int scene3dEntitiesClearingsIn(const Scene3dEntityState *state,
                               float (*clear)[4], int max) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int count = es->clearCount < max ? es->clearCount : max;
  if (count > 0) memcpy(clear, es->clear, (size_t)count * sizeof(es->clear[0]));
  return count;
}

int scene3dEntitiesSelfClearingIn(const Scene3dEntityState *state) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  return es->clearSelf >= 0 && es->clearSelf < es->clearCount
             ? es->clearSelf
             : -1;
}

/* y is the height of the middle of what stands there. The player's own tank
   and builder (own) go before every other, so they keep theirs when there
   are more than SCENE3D_CLEARINGS_MAX: one of them takes the place of the
   last other one in the list when it is full. Returns where in the list it
   went, -1 where it was left out. */
static int fxClearing(Scene3dEntityState *es, float x, float y, float z,
                      float reach, bool own) {
  float *c;
  int at = own ? es->clearOwn : es->clearCount;
  if (at >= SCENE3D_CLEARINGS_MAX) return -1;
  if (es->clearCount >= SCENE3D_CLEARINGS_MAX) es->clearCount--;
  memmove(es->clear[at + 1], es->clear[at],
          (size_t)(es->clearCount - at) * sizeof(es->clear[0]));
  es->clearCount++;
  if (own) es->clearOwn++;
  if (es->clearSelf >= at) es->clearSelf++;
  c = es->clear[at];
  c[0] = x;
  c[1] = y;
  c[2] = z;
  c[3] = reach;
  return at;
}

bool scene3dEntitiesTakeBuiltIn(Scene3dEntityState *state) {
  Scene3dEntityState *es = fxOf(state);
  bool built = es->built;
  es->built = false;
  return built;
}

/* ---- tanks ---- */

/* Where a tank's aerial stands, from its middle, on the ground: x to the
 * east and z to the south. */
static void fxAerialFoot(const Scene3dFixedPoints *pts, float heading,
                         float *x, float *z) {
  float rx = cosf(heading), rz = sinf(heading);   /* to its right */
  float bx = -sinf(heading), bz = cosf(heading);  /* back */
  *x = rx * pts->aerialX + bx * pts->aerialZ;
  *z = rz * pts->aerialX + bz * pts->aerialZ;
}

static void fxAerialStill(FxTank *t) {
  memset(t->bend, 0, sizeof t->bend);
  memset(t->bendRate, 0, sizeof t->bendRate);
  memset(t->footVel, 0, sizeof t->footVel);
  memset(t->footAcc, 0, sizeof t->footAcc);
}

/* Throws a tank's aerial: its tip set going `forward` radians a second
 * towards the tank's front and `right` towards its right. */
static void fxAerialKick(FxTank *t, float forward, float right) {
  t->bendRate[0] += forward;
  t->bendRate[1] += right;
}

/* Moves a tank's aerial on by dt, its foot having moved (footX, footZ)
 * squares over the ground since the last build. */
static void fxAerialMove(Scene3dEntityState *es, FxTank *t, int player,
                         float heading, float footX, float footZ, float dt) {
  const float w = FX_AERIAL_FREQ;
  float ease, ax, az, fwdX, fwdZ, rightX, rightZ, target[2], left;
  float sway = es->clock * FX_AERIAL_SWAY_RATE + (float)player * 1.7f;
  int c;

  if (dt <= 0.0f) return;
  ease = 1.0f - expf(-dt * FX_AERIAL_EASE);
  ax = t->footVel[0];
  az = t->footVel[1];
  t->footVel[0] += (footX / dt - t->footVel[0]) * ease;
  t->footVel[1] += (footZ / dt - t->footVel[1]) * ease;
  /* The gain in speed is eased a second time: the speed alone still steps
     from one game tick to the next. */
  t->footAcc[0] += ((t->footVel[0] - ax) / dt - t->footAcc[0]) * ease;
  t->footAcc[1] += ((t->footVel[1] - az) / dt - t->footAcc[1]) * ease;

  fwdX = sinf(heading);
  fwdZ = -cosf(heading);
  rightX = cosf(heading);
  rightZ = sinf(heading);
  /* The tip is left behind by whatever the foot does: back as it gains
     speed forward, out of a turn, which pulls the foot in, and back into
     the wind it makes going forward. */
  target[0] = -FX_AERIAL_ACCEL * (t->footAcc[0] * fwdX + t->footAcc[1] * fwdZ) -
              FX_AERIAL_SPEED * (t->footVel[0] * fwdX + t->footVel[1] * fwdZ) +
              FX_AERIAL_SWAY * sinf(sway);
  target[1] =
      -FX_AERIAL_SIDE * (t->footAcc[0] * rightX + t->footAcc[1] * rightZ) +
      FX_AERIAL_SWAY * 0.7f * sinf(sway * 1.37f + 0.8f);

  /* Small steps, so that a slow or uneven frame rate moves it the same. */
  left = dt < FX_AERIAL_DT_MAX ? dt : FX_AERIAL_DT_MAX;
  while (left > 0.0f) {
    float h = left < FX_AERIAL_STEP ? left : FX_AERIAL_STEP;
    left -= h;
    for (c = 0; c < 2; c++) {
      t->bendRate[c] += h * (w * w * (target[c] - t->bend[c]) -
                             2.0f * FX_AERIAL_DAMP * w * t->bendRate[c]);
      t->bend[c] += h * t->bendRate[c];
    }
  }
  /* However hard it was thrown, it is kept within reach of the spring. */
  for (c = 0; c < 2; c++) {
    if (t->bend[c] > 3.0f * FX_AERIAL_MAX || t->bend[c] < -3.0f * FX_AERIAL_MAX) {
      t->bend[c] = t->bend[c] > 0.0f ? 3.0f * FX_AERIAL_MAX : -3.0f * FX_AERIAL_MAX;
      t->bendRate[c] = 0.0f;
    }
  }
}

static void fxScatter(Scene3dEntityState *es, const OverviewMap *om,
                      const uint8_t *heights, int mx, int my, float fromX,
                      float fromZ);

/* A track's run, in links, kept within 64 so a float holds it finely. */
static float fxRunKept(double run) {
  return (float)(run - floor(run / 64.0) * 64.0);
}

/* A tank's next piece of print starts where it is now. */
static void fxTreadFrom(FxTank *t, float heading) {
  t->markHeading = heading;
  t->markRun[0] = fxRunKept(t->run[0]);
  t->markRun[1] = fxRunKept(t->run[1]);
}

/* A puff of tracks' dust at ultra quality, kept apart from the other puffs
 * (the last FX_TRACK_PUFFS), so that no smoke is lost to it. */
static FxPuff *fxAddDust(Scene3dEntityState *es, float x, float y, float z,
                         float rise, float spread, float life,
                         const uint8_t rgba[4]) {
  FxPuff *p = NULL;
  int i;
  for (i = FX_PUFFS; i < FX_PUFFS + FX_TRACK_PUFFS; i++) {
    if (!es->puff[i].used) {
      p = &es->puff[i];
      break;
    }
    if (p == NULL || es->puff[i].age / es->puff[i].life > p->age / p->life) {
      p = &es->puff[i];
    }
  }
  p->used = true;
  p->pos[0] = x;
  p->pos[1] = y;
  p->pos[2] = z;
  p->drift[0] = (fxRandom(es) - 0.5f) * spread + FX_WIND_X * 0.22f;
  p->drift[1] = rise * (0.7f + 0.6f * fxRandom(es));
  p->drift[2] = (fxRandom(es) - 0.5f) * spread + FX_WIND_Z * 0.22f;
  /* Turned only a little: it is wide and low as it faces the eye. */
  p->heading = (fxRandom(es) - 0.5f) * 0.6f;
  p->age = 0.0f;
  p->life = life * (0.8f + 0.4f * fxRandom(es));
  p->scale = 1.0f;
  memcpy(p->rgba, rgba, 4);
  p->hurt = false;
  p->dust = true;
  p->thin = 0.0f;
  p->billow = false;
  p->drag = 0.0f;
  p->grow = 0.0f;
  return p;
}

/* What a tank's tracks throw up at ultra quality on land that is not water:
 * dust off the back of each track, by how fast the track runs, how hard the
 * tank turns and how hard it gains speed, and clods on a hard turn or a hard
 * start on soft ground. fx, fz is the way the tank faces. */
static void fxTrackDust(Scene3dEntityState *es, FxTank *t,
                        const Scene3dPlacement *p, Scene3dGroundKind kind,
                        float fx, float fz, float dt) {
  const uint8_t *colour, *clod = NULL;
  float much, life, rise, pace, turn, gain, ease;
  int side;
  switch (kind) {
    case SCENE3D_GROUND_ROAD:
      /* The road's dust colour, drawn a third fainter than the others. */
      colour = es->colours.kRoadPuff;
      much = 0.45f;
      break;
    case SCENE3D_GROUND_SWAMP:
      colour = es->colours.kMud;
      clod = es->colours.kMud;
      much = 0.70f;
      break;
    case SCENE3D_GROUND_CRATER:
    case SCENE3D_GROUND_RUBBLE:
      colour = es->colours.kRoadDust;
      clod = es->colours.kGrit;
      much = 0.95f;
      break;
    case SCENE3D_GROUND_FOREST:
      colour = es->colours.kFloorDust;
      clod = es->colours.kEarth;
      much = 0.55f;
      break;
    case SCENE3D_GROUND_GRASS:
      colour = es->colours.kEarthDust;
      clod = es->colours.kEarth;
      much = 0.70f;
      break;
    default:
      /* A bridge, a base's pad, a boat: nothing to kick up. */
      t->dustIn[0] = t->dustIn[1] = 0.0f;
      return;
  }
  if (dt <= 0.0f) return;
  pace = 0.5f * (fabsf(t->speed[0]) + fabsf(t->speed[1]));
  turn = fabsf(t->speed[0] - t->speed[1]);
  ease = 1.0f - expf(-dt * 6.0f);
  gain = (pace - t->pace) / dt;
  t->pace = pace;
  t->gain += (gain - t->gain) * ease;
  gain = t->gain > 0.0f ? t->gain : 0.0f;
  life = kind == SCENE3D_GROUND_SWAMP ? 0.9f : 1.6f;
  rise = kind == SCENE3D_GROUND_SWAMP ? 0.05f : 0.10f;
  for (side = 0; side < 2; side++) {
    float run = fabsf(t->speed[side]) / FX_DUST_TOP;
    float churn = much * (0.75f * run + 0.30f * turn / FX_DUST_TOP +
                          0.20f * gain / FX_DUST_TOP);
    float sideways = side == 0 ? -FX_TRACK_GAUGE : FX_TRACK_GAUGE;
    int made = 0;
    if (churn < 0.06f) {
      t->dustIn[side] = 0.3f * fxRandom(es);
      continue;
    }
    if (churn > 1.4f) churn = 1.4f;
    t->dustIn[side] -= dt * FX_DUST_RATE * churn;
    while (t->dustIn[side] <= 0.0f && made < 3) {
      float back = 0.36f + 0.08f * fxRandom(es);
      float out = sideways + (fxRandom(es) - 0.5f) * 0.06f;
      float x = p->pos[0] - fx * back - fz * out;
      float z = p->pos[2] - fz * back + fx * out;
      FxPuff *d = fxAddDust(es, x, p->pos[1] + FX_DUST_HIGH, z, rise, 0.16f,
                            life, colour);
      /* Thrown back off the track, low and wide, and the less of it the
         slower the track runs. */
      d->drift[0] -= fx * (0.10f + 0.20f * run);
      d->drift[2] -= fz * (0.10f + 0.20f * run);
      d->scale = 0.90f + 0.70f * (churn < 1.0f ? churn : 1.0f);
      /* A road gives up little: its puffs are three quarters the size. */
      if (kind == SCENE3D_GROUND_ROAD) d->scale *= 0.75f;
      d->thin = 0.16f - 0.16f * (churn < 1.0f ? churn : 1.0f);
      t->dustIn[side] += 1.0f;
      made++;
    }
    if (t->dustIn[side] < 0.0f) t->dustIn[side] = 0.0f;
  }
  /* Clods off the outside track of a hard turn, or off both as it sets off
     hard, and in swamp mud off both whenever it goes at any pace. */
  t->clodIn -= dt;
  if (clod != NULL && t->clodIn <= 0.0f &&
      (turn > 1.0f || gain > 2.5f ||
       (kind == SCENE3D_GROUND_SWAMP && pace > 0.6f))) {
    float sideways = turn > 1.0f ? (t->speed[0] > t->speed[1] ? -FX_TRACK_GAUGE
                                                              : FX_TRACK_GAUGE)
                                 : (fxRandom(es) < 0.5f ? -FX_TRACK_GAUGE
                                                        : FX_TRACK_GAUGE);
    float x = p->pos[0] - fx * 0.34f - fz * sideways;
    float z = p->pos[2] - fz * 0.34f + fx * sideways;
    FxSpot *c = fxSpot(es, es->debris, FX_DEBRIS, x, p->pos[1] + 0.01f, z);
    c->heading = p->heading + (fxRandom(es) - 0.5f) * 1.2f;
    c->scale = 0.32f + 0.10f * fxRandom(es);
    memcpy(c->rgba, clod, 4);
    t->clodIn = FX_CLOD_EVERY * (0.8f + 0.4f * fxRandom(es));
  }
}

/* Dust or wake behind a tank that has moved since the last build, the run of
 * its tracks, its exhaust, the spray it throws up wading and the marks it
 * leaves. Fills the placement's motion. */
static void fxTankMoved(Scene3dEntityState *es, Scene3dPlacement *p,
                        const OverviewMap *om, const uint8_t *heights,
                        float dt) {
  const uint8_t *colour;
  FxTank *t;
  Scene3dGroundKind kind;
  float dx, dz, moved, step, life, rise, forward, turned, ease, pace;
  float fx = sinf(p->heading), fz = -cosf(p->heading);
  bool boat = (p->flags & SCENE3D_ENT_ON_BOAT) != 0;
  bool fresh = false;
  int made = 0, side;

  if (p->playerNum >= MAX_TANKS) return;
  t = &es->tank[p->playerNum];
  dx = p->pos[0] - t->x;
  dz = p->pos[2] - t->z;
  moved = sqrtf(dx * dx + dz * dz);
  step = moved;
  turned = remainderf(p->heading - t->heading, TWO_PI_F);
  if (!t->seen || moved > FX_JUMP) {
    moved = 0.0f;
    turned = 0.0f;
    dx = dz = 0.0f;
    t->owed = 0.0f;
    t->speed[0] = t->speed[1] = 0.0f;
    t->linksStep[0] = t->linksStep[1] = 0.0f;
    t->wake = 0.0f;
    t->marking = false;
    t->pace = t->gain = 0.0f;
    t->dustIn[0] = t->dustIn[1] = 0.0f;
    t->smoke = 0.3f + 0.3f * fxRandom(es);
    fxAerialStill(t);
    /* Its wake, if it left one, does not join the place it is now. */
    es->trail[p->playerNum].count = 0;
    fresh = true;
  }
  /* Its boat flag has changed since the build before: a boat taken or left,
     if a square is seen to change with it (fxBoatSplashes). Where it was on
     the water: where it is now, on the boat, or where it was before it
     left. */
  if (!fresh && !es->gap && ((t->flags ^ p->flags) & SCENE3D_ENT_ON_BOAT) &&
      fxSplashesOn(es)) {
    t->boatAt = es->clock;
    t->boatOn = boat;
    t->boatX = boat ? p->pos[0] : t->x;
    t->boatZ = boat ? p->pos[2] : t->z;
  }
  /* The aerial, from how far its foot moved: with the tank, and round with
     it as it turned. It stands straight with the tank's motion off, and on
     the build that has nothing before it to go by. */
  if (!fxMotion(es)) {
    fxAerialStill(t);
  } else if (!fresh) {
    float wasX, wasZ, nowX, nowZ;
    fxAerialFoot(fxPoints(es), t->heading, &wasX, &wasZ);
    fxAerialFoot(fxPoints(es), p->heading, &nowX, &nowZ);
    if (turned == 0.0f) {
      wasX = nowX;
      wasZ = nowZ;
    }
    fxAerialMove(es, t, p->playerNum, p->heading, dx + nowX - wasX,
                 dz + nowZ - wasZ, dt);
  }
  /* Drawn bent no further than FX_AERIAL_MAX, easing into it. */
  p->aerial[0] = FX_AERIAL_MAX * tanhf(t->bend[0] / FX_AERIAL_MAX);
  p->aerial[1] = FX_AERIAL_MAX * tanhf(t->bend[1] / FX_AERIAL_MAX);
  forward = dx * fx + dz * fz;
  /* Driven in among the trees in sight of the player, from outside them:
     birds there fly up. A tank that comes into the lists already among
     them was out of sight a moment ago, and starts nothing. */
  if (!fresh && (p->flags & SCENE3D_ENT_IN_TREES) &&
      !(t->flags & SCENE3D_ENT_IN_TREES)) {
    fxScatter(es, om, heights, (int)floorf(p->pos[0]), (int)floorf(p->pos[2]),
              t->x, t->z);
  }
  t->seen = true;
  t->goneAt = 0.0f;
  t->flags = p->flags;
  t->x = p->pos[0];
  t->y = p->pos[1];
  t->z = p->pos[2];
  t->heading = p->heading;
  t->owed += moved;
  kind = kindAt(om, p->pos[0], p->pos[2]);

  /* The lists move a tank once a sim tick and a picture is drawn more often,
     so the speed is eased over a few frames and the tracks run by it. A
     track on the outside of a turn runs further. */
  ease = dt > 0.0f ? 1.0f - expf(-dt * 9.0f) : 0.0f;
  for (side = 0; side < 2; side++) {
    float run = forward + (side == 0 ? turned : -turned) * FX_TRACK_GAUGE;
    float now = dt > 0.0f ? run / dt : 0.0f;
    float perFrame;
    if (boat) now = 0.0f;
    t->speed[side] += (now - t->speed[side]) * ease;
    if (fabsf(t->speed[side]) < 0.01f) t->speed[side] = 0.0f;
    /* Links go back along the ground as the tank goes forward. */
    t->links[side] -= t->speed[side] * dt * FX_LINKS;
    t->run[side] -= (double)(t->speed[side] * dt * FX_LINKS);
    t->links[side] -= floorf(t->links[side] / 64.0f) * 64.0f;
    p->trackLinks[side] = t->run[side];
    /* A build that moves no time on (the game paused) blurs the track as
       the last one did, so the picture stands as it was. The blur is eased
       too: a frame with no sim tick in it, or a frame longer or shorter
       than the last, would otherwise step it up and down, and the tracks'
       light and dark links (bright enough to bloom) flash on and off as
       the tank drives. */
    if (dt > 0.0f) {
      float want = fabsf(t->speed[side]) * dt * FX_LINKS;
      t->linksStep[side] += (want - t->linksStep[side]) *
                            (1.0f - expf(-dt * 3.0f));
    }
    perFrame = t->linksStep[side];
    p->anim[side == 0 ? SCENE3D_ANIM_TRACK_LEFT : SCENE3D_ANIM_TRACK_RIGHT] =
        scene3dAnimTrack(t->links[side], fxClamp01((perFrame - 0.22f) / 0.30f));
  }
  pace = dt > 0.0f ? moved / dt : 0.0f;
  t->wake += (fxClamp01(pace / FX_TRAIL_TOP) - t->wake) *
             (dt > 0.0f ? 1.0f - expf(-dt * 3.0f) : 0.0f);
  p->anim[SCENE3D_ANIM_BOW_WAVE] = boat ? t->wake : 0.0f;

  /* Exhaust: a small dark puff from one of the two pipes at the back of the
     engine deck (the models' exhaust points), slowly at rest and quicker
     under way. */
  if (!boat && fxMotion(es) && fxPoints(es)->exhaust) {
    t->smoke -= dt;
    if (t->smoke <= 0.0f) {
      const Scene3dFixedPoints *pts = fxPoints(es);
      bool going = fabsf(t->speed[0]) + fabsf(t->speed[1]) > 0.4f;
      float sideways = fxRandom(es) < 0.5f ? -pts->exhaustX : pts->exhaustX;
      FxPuff *e = fxAddPuff(es, p->pos[0] - fx * pts->exhaustZ - fz * sideways,
                            p->pos[1] + pts->exhaustHeight,
                            p->pos[2] - fz * pts->exhaustZ + fx * sideways,
                            going ? 0.38f : 0.26f, 0.10f, going ? 0.55f : 0.75f,
                            es->colours.kExhaust);
      e->scale = going ? 0.42f : 0.32f;
      e->drift[0] -= fx * 0.25f;
      e->drift[2] -= fz * 0.25f;
      t->smoke = going ? 0.16f : 0.50f;
    }
  }
  fxHurtSmoke(es, t, p, fx, fz, boat ? fxPoints(es)->boatDeck : 0.0f, fresh,
              dt);

  /* Track marks, a piece at a time, wherever the ground takes them. */
  if (boat || !fxTakesTracks(es, kind)) {
    t->marking = false;
  } else if (!t->marking) {
    t->marking = true;
    t->markX = p->pos[0];
    t->markZ = p->pos[2];
    fxTreadFrom(t, p->heading);
  } else if (step > FX_STEP_MAX || es->gap) {
    /* It was put here, or nobody was looking while it came: the ground
       between is not known to have had it on it. */
    t->markX = p->pos[0];
    t->markZ = p->pos[2];
    fxTreadFrom(t, p->heading);
  } else if (fxFull(es)) {
    /* A print a short piece at a time, and a piece for a turn on the spot,
       each from where the last ended. */
    float mx = p->pos[0] - t->markX, mz = p->pos[2] - t->markZ;
    float swung = fabsf(remainderf(p->heading - t->markHeading, TWO_PI_F));
    if (mx * mx + mz * mz >= FX_TREAD_EVERY * FX_TREAD_EVERY ||
        swung >= FX_TREAD_TURN) {
      float runNow[2];
      runNow[0] = fxRunKept(t->run[0]);
      runNow[1] = fxRunKept(t->run[1]);
      fxTreadMark(es, heights, om, t->markX, t->markZ, t->markHeading,
                  t->markRun, p->pos[0], p->pos[2], p->heading, runNow);
      t->markX = p->pos[0];
      t->markZ = p->pos[2];
      fxTreadFrom(t, p->heading);
    }
  } else {
    float mx = p->pos[0] - t->markX, mz = p->pos[2] - t->markZ;
    if (mx * mx + mz * mz >= FX_MARK_EVERY * FX_MARK_EVERY) {
      fxTrackMark(es, heights, om, t->markX, t->markZ, p->pos[0], p->pos[2]);
      t->markX = p->pos[0];
      t->markZ = p->pos[2];
    }
  }

  /* Out of the water, the first ring as it wades in comes at once. */
  if (boat || !isWaterKind(kind)) {
    t->ringIn = 0.0f;
    t->ringRun = t->ringTurn = 0.0f;
  }
  if (boat) {
    /* A boat leaves a wake where its stern has been, which bends as it
       turns, and pushes up white water at its bow (the model's own). */
    float sx = p->pos[0] - fx * FX_TRAIL_STERN;
    float sz = p->pos[2] - fz * FX_TRAIL_STERN;
    fxTrailNote(es, &es->trail[p->playerNum], sx, p->pos[1], sz,
                FX_WAKE_LIFE, t->wake, FX_TRAIL_BEAM, t->wake * FX_TRAIL_TOP);
    t->owed = 0.0f;
    return;
  } else if (isWaterKind(kind)) {
    /* Wading: a ring spreads on the water as it wades in; moving, it leaves
       a small wake, and standing, gentle rings spread round it. Spray is
       thrown up at both sides as it pushes through. */
    if (!fxFewEffects(es)) {
      bool going = t->wake * FX_TRAIL_TOP > FX_RING_GOING;
      float sx = p->pos[0] - fx * FX_WADE_STERN;
      float sz = p->pos[2] - fz * FX_WADE_STERN;
      float y = fxHeightAt(es, heights, p->pos[0], p->pos[2]) +
                fxWaterLevelOf(es, kind);
      fxTrailNote(es, &es->trail[p->playerNum], sx, y, sz, FX_WADE_LIFE,
                  FX_WADE_PUSH * t->wake, FX_WADE_BEAM,
                  t->wake * FX_TRAIL_TOP);
      if (!going) t->ringIn -= dt;
      if (t->ringIn <= 0.0f) {
        FxSpot *r = fxSpot(es, es->ripple, FX_RIPPLES, p->pos[0], y,
                           p->pos[2]);
        r->scale = FX_RING_SCALE;
        r->param = SCENE3D_RIPPLE_GENTLE;
        t->ringIn = going ? FX_RING_SETTLE : FX_RING_STILL;
      }
      if (fxWaterRingsShown(es)) {
        /* Rings from the hull as it pushes through, a little ahead of its
           middle; and one when it swings round on the spot. */
        t->ringRun += moved;
        t->ringTurn = going ? 0.0f : t->ringTurn + fabsf(turned);
        if ((going && t->ringRun >= FX_WADE_RING_EVERY) ||
            t->ringTurn >= FX_WADE_RING_TURN) {
          FxSpot *r = fxRingSlot(es, p->pos[0] + fx * 0.12f, y,
                                 p->pos[2] + fz * 0.12f, true);
          if (r != NULL) {
            r->scale = going ? 0.45f + 0.35f * t->wake : 0.70f;
            r->param = SCENE3D_RIPPLE_GENTLE;
          }
          t->ringRun = t->ringTurn = 0.0f;
        }
      }
    }
    while (t->owed >= FX_DUST_EVERY * 0.6f && made < 2) {
      float sideways = (made == 0 ? 0.30f : -0.30f) + (fxRandom(es) - 0.5f) * 0.1f;
      float ahead = 0.25f * (fxRandom(es) - 0.3f);
      FxPuff *s = fxAddPuff(es, p->pos[0] + fx * ahead - fz * sideways,
                            p->pos[1] + SCENE3D_WADE_DEPTH + 0.03f,
                            p->pos[2] + fz * ahead + fx * sideways, 0.55f,
                            0.35f, 0.45f, es->colours.kWake);
      s->scale = 0.55f;
      t->owed -= FX_DUST_EVERY * 0.6f;
      made++;
    }
    if (t->owed > FX_DUST_EVERY) t->owed = FX_DUST_EVERY;
    return;
  } else if (fxFull(es)) {
    fxTrackDust(es, t, p, kind, fx, fz, dt);
    t->owed = 0.0f;
    return;
  } else {
    switch (kind) {
      case SCENE3D_GROUND_ROAD:
      case SCENE3D_GROUND_BRIDGE:
      case SCENE3D_GROUND_BASE:
        /* Nothing to kick up. */
        t->owed = 0.0f;
        return;
      case SCENE3D_GROUND_SWAMP:
        colour = es->colours.kMud;
        break;
      case SCENE3D_GROUND_CRATER:
      case SCENE3D_GROUND_RUBBLE:
        colour = es->colours.kGrit;
        break;
      default:
        colour = es->colours.kDust;
        break;
    }
    life = FX_DUST_LIFE;
    rise = 0.22f;
  }
  while (t->owed >= FX_DUST_EVERY && made < 2) {
    float back = 0.36f + 0.10f * fxRandom(es);
    float sideways = (fxRandom(es) - 0.5f) * 0.44f;
    t->owed -= FX_DUST_EVERY;
    fxAddPuff(es, p->pos[0] - fx * back - fz * sideways, p->pos[1] + 0.07f,
              p->pos[2] - fz * back + fx * sideways, rise, 0.25f, life, colour);
    made++;
  }
  if (t->owed > FX_DUST_EVERY) t->owed = FX_DUST_EVERY;
}

/* A tank on its boat at (x, z) riding the swell at ultra quality: the sea
 * and how far out it is are blended between the middles of the four squares
 * round it, so that nothing changes at once as it crosses from river to
 * sea. */
static void fxSwell(const Scene3dEntityState *es, const OverviewMap *om,
                    Scene3dPlacement *p) {
  float fx = p->pos[0] - 0.5f, fz = p->pos[2] - 0.5f;
  int mx = (int)floorf(fx), my = (int)floorf(fz);
  float ax = fx - (float)mx, az = fz - (float)my;
  float sea = 0.0f, open = 0.0f;
  int i, j;
  if (fxDetail(es)->water < SCENE3D_WATER_SWELL || !es->swellTold ||
      om == NULL) {
    return;
  }
  for (j = 0; j < 2; j++) {
    for (i = 0; i < 2; i++) {
      float w = (i ? ax : 1.0f - ax) * (j ? az : 1.0f - az);
      float s, o;
      fxSeaOf(om, mx + i, my + j, &s, &o);
      sea += s * w;
      open += o * w;
    }
  }
  scene3dSwellPose(p->pos[0], p->pos[2], es->swellTime, p->heading, open, sea,
                   p->swell);
}

/* How far a tank's hull is rocked back, nose up, by its gun having fired:
 * a swing that dies away. Less on a boat, and none with the tank's motion
 * off. */
static float fxRock(const Scene3dEntityState *es, FxTank *t, bool boat) {
  float age = es->clock - t->rockAt;
  if (t->rockAt <= 0.0f || !fxMotion(es)) return 0.0f;
  if (age >= FX_ROCK_TIME || age < 0.0f) {
    t->rockAt = 0.0f;
    return 0.0f;
  }
  return (boat ? FX_ROCK_BOAT : FX_ROCK_TANK) * expf(-age / FX_ROCK_SETTLE) *
         sinf(age * FX_ROCK_RATE);
}

/* Whether the player can see what stands on a square in this frame. */
static bool fxInSight(const OverviewMap *om, int mx, int my) {
  uint8_t flags;
  if (om == NULL || mx < 0 || mx >= MAP_ARRAY_SIZE || my < 0 ||
      my >= MAP_ARRAY_SIZE) {
    return false;
  }
  flags = om->flags[mx][my];
  return (flags & OVERVIEW_F_LIVE) != 0 && (flags & OVERVIEW_F_SIGHT) != 0 &&
         (flags & OVERVIEW_F_HIDDEN) == 0;
}

/* Whether a tank at (x, z) that is in the lists now would still be in them
 * after one more step whichever way it went: its square and the eight round
 * it are all in sight and none is forest, which hides a tank. A tank that
 * leaves the lists from such a place did not drive out of sight. */
static bool fxCannotHide(const OverviewMap *om, float x, float z) {
  int mx = (int)floorf(x), my = (int)floorf(z), i, j;
  for (i = -1; i <= 1; i++) {
    for (j = -1; j <= 1; j++) {
      if (!fxInSight(om, mx + i, my + j)) return false;
      if (scene3dGroundKindOfTile(om->tile[mx + i][my + j]) ==
          SCENE3D_GROUND_FOREST) {
        return false;
      }
    }
  }
  return true;
}

/* ---- pillboxes firing, and tanks hit ---- */

static Scene3dPlacement *fxPlace(Scene3dPlacement *out, int maxOut, int *count,
                                 Scene3dPlacement *spare, uint8_t kind,
                                 int param, const uint8_t rgba[4]);

/* Whether a shell first listed at (x, z) going `heading` has just left a
 * pillbox: one with armour on a square in sight, whose middle the shell's
 * line runs back through, FX_PILL_FROM to FX_PILL_TO behind it and no more
 * than FX_PILL_ASIDE off the line. Gives the square and returns how far
 * behind the shell its middle is, or -1 for none. A tank cannot stand on a
 * square with a pillbox that has armour, so a tank's middle is never there. */
static float fxPillShotFrom(const OverviewMap *om, float x, float z,
                            float heading, int *mx, int *my) {
  float fx = sinf(heading), fz = -cosf(heading);
  float mid = 0.5f * (FX_PILL_FROM + FX_PILL_TO), closest = FX_PILL_ASIDE;
  float behind = -1.0f;
  int cx = (int)floorf(x - fx * mid), cz = (int)floorf(z - fz * mid), i, j;
  if (om == NULL) return -1.0f;
  for (i = -1; i <= 1; i++) {
    for (j = -1; j <= 1; j++) {
      int sx = cx + i, sz = cz + j, armour = 0;
      float dx, dz, along, aside;
      if (!fxInSight(om, sx, sz) ||
          !scene3dGroundPillOfTile(om->tile[sx][sz], &armour, NULL) ||
          armour <= 0) {
        continue;
      }
      dx = x - ((float)sx + 0.5f);
      dz = z - ((float)sz + 0.5f);
      along = dx * fx + dz * fz;
      aside = fabsf(dx * fz - dz * fx);
      if (along < FX_PILL_FROM || along > FX_PILL_TO || aside > closest) {
        continue;
      }
      closest = aside;
      behind = along;
      *mx = sx;
      *my = sz;
    }
  }
  return behind;
}

/* Square (mx, my)'s pillbox has fired a shell going `heading`: its flash is
 * placed from now on for FX_PILL_FLASH_TIME (fxDrawPillShots), and at ultra
 * quality a little smoke rolls out of the slit, slowing and hanging for a
 * moment. With every slot in use the oldest makes way. */
static void fxPillFired(Scene3dEntityState *es, const uint8_t *heights,
                        int mx, int my, float heading) {
  float cx = (float)mx + 0.5f, cz = (float)my + 0.5f;
  float fx = sinf(heading), fz = -cosf(heading);
  float slit[3];
  bool again = false;
  int i, slot = 0, k;
  for (i = 0; i < FX_PILL_SHOTS; i++) {
    if (es->pillShot[i].at > 0.0f && es->pillShot[i].mx == mx &&
        es->pillShot[i].my == my &&
        es->clock - es->pillShot[i].at < FX_PILL_SMOKE_AGAIN) {
      again = true;
    }
    if (es->pillShot[i].at < es->pillShot[slot].at) slot = i;
  }
  es->pillShot[slot].mx = (uint8_t)mx;
  es->pillShot[slot].my = (uint8_t)my;
  es->pillShot[slot].heading = heading;
  es->pillShot[slot].at = es->clock;
  if (!fxFull(es)) return;
  slit[0] = cx + fx * FX_PILL_GUN_OUT;
  slit[1] = fxHeightAt(es, heights, cx, cz) + FX_PILL_GUN_HIGH;
  slit[2] = cz + fz * FX_PILL_GUN_OUT;
  for (k = 0; k < (again ? 1 : 3); k++) {
    float side = (k & 1) ? 1.0f : -1.0f;
    float along = 0.04f + 0.10f * (float)k;
    float aside = side * 0.02f * (float)k;
    float speed = 1.3f - 0.3f * (float)k + 0.3f * fxRandom(es);
    float spread = side * (0.20f + 0.45f * fxRandom(es));
    FxPuff *f = fxAddPuff(es, slit[0] + fx * along - fz * aside,
                          slit[1] + 0.01f * (float)k,
                          slit[2] + fz * along + fx * aside, 0.10f, 0.08f,
                          FX_PILL_SMOKE_LIFE, es->colours.kPillGunSmoke);
    f->billow = true;
    f->drift[0] += fx * speed - fz * spread;
    f->drift[2] += fz * speed + fx * spread;
    f->drag = 2.4f;
    f->scale = 0.11f + 0.03f * (float)k;
    f->grow = 2.2f;
    f->thin = 0.25f;
  }
}

/* The flash at each pillbox that has just fired: at its slit facing the way
 * the shell went, through the stages of a gun's flash. */
static void fxDrawPillShots(Scene3dEntityState *es, const uint8_t *heights,
                            Scene3dPlacement *out, int maxOut, int *count,
                            Scene3dPlacement *spare) {
  int i;
  for (i = 0; i < FX_PILL_SHOTS; i++) {
    float age = es->clock - es->pillShot[i].at;
    float cx = (float)es->pillShot[i].mx + 0.5f;
    float cz = (float)es->pillShot[i].my + 0.5f;
    float h = es->pillShot[i].heading;
    int stage;
    Scene3dPlacement *p;
    if (es->pillShot[i].at <= 0.0f || age < 0.0f ||
        age >= FX_PILL_FLASH_TIME) {
      continue;
    }
    stage = (int)(age / FX_PILL_FLASH_TIME *
                  (float)SCENE3D_MUZZLE_FLASH_STAGES);
    if (stage >= SCENE3D_MUZZLE_FLASH_STAGES) {
      stage = SCENE3D_MUZZLE_FLASH_STAGES - 1;
    }
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_MUZZLE_FLASH,
                stage + (fxFull(es) ? SCENE3D_FLASH_FULL : 0),
                kScene3dColourPlain);
    p->heading = h;
    p->pos[0] = cx + sinf(h) * FX_PILL_GUN_OUT;
    p->pos[1] = fxHeightAt(es, heights, cx, cz) + FX_PILL_GUN_HIGH;
    p->pos[2] = cz - cosf(h) * FX_PILL_GUN_OUT;
    p->scale = FX_PILL_FLASH_SCALE;
  }
}

/* A tank listed in this build at `pos` facing `heading` whose damage the
 * host said rose a moment ago (hitOwed) was hit. Where: a shell of the
 * build before within FX_HIT_NEAR of it and coming at it hit the side it
 * came from; with none, an explosion first seen within FX_HIT_NEAR in the
 * last FX_HIT_WAIT seconds went off on the side it is on; with neither, or
 * an explosion on its middle, the hit is on top. Its aerial is thrown away
 * from it. Nothing at low quality, after a pause, or for a rise that waited
 * longer than FX_HIT_WAIT for the tank to be listed. */
static void fxHitNote(Scene3dEntityState *es, FxTank *t, const float pos[3],
                      float heading) {
  float fx = sinf(heading), fz = -cosf(heading);
  float best = FX_HIT_NEAR * FX_HIT_NEAR, wx = 0.0f, wz = 0.0f;
  float ua, uc, len, reach;
  float owed = t->hitOwed;
  bool found = false;
  int i;
  t->hitOwed = 0.0f;
  if (owed <= 0.0f || es->gap || !fxMotion(es) ||
      es->clock - owed > FX_HIT_WAIT) {
    return;
  }
  for (i = 0; i < es->shellCount; i++) {
    float sh = (float)(es->shell[i].frame - SHELL_DIR0) * (TWO_PI_F / 16.0f);
    float sx = sinf(sh), sz = -cosf(sh);
    float dx = pos[0] - es->shell[i].x, dz = pos[2] - es->shell[i].z;
    float d = dx * dx + dz * dz;
    if (d >= best || dx * sx + dz * sz <= 0.0f) continue;
    best = d;
    wx = -sx;
    wz = -sz;
    found = true;
  }
  for (i = 0; i < FX_BANGS && !found; i++) {
    float dx = es->bang[i].x - pos[0], dz = es->bang[i].z - pos[2];
    float d = dx * dx + dz * dz;
    if (es->bang[i].seenAt <= 0.0f || !es->bang[i].fresh ||
        es->clock - es->bang[i].seenAt > FX_HIT_WAIT || d >= best) {
      continue;
    }
    best = d;
    wx = dx;
    wz = dz;
  }
  len = sqrtf(wx * wx + wz * wz);
  t->hitAt = es->clock;
  if (len < 0.1f) {
    /* On top: its aerial is thrown back. */
    t->hitAlong = t->hitAcross = 0.0f;
    t->hitHigh = FX_HIT_TOP;
    t->hitOut[0] = t->hitOut[1] = 0.0f;
    fxAerialKick(t, -0.6f * FX_HIT_JOLT, 0.0f);
    return;
  }
  /* The way out to the hit, forward and to the right, and where that way
     leaves the hull's box, a little in. */
  ua = (wx * fx + wz * fz) / len;
  uc = (wz * fx - wx * fz) / len;
  reach = 1e6f;
  if (fabsf(ua) > 1e-4f) reach = SCENE3D_TANK_LENGTH * 0.5f / fabsf(ua);
  if (fabsf(uc) > 1e-4f && SCENE3D_TANK_WIDTH * 0.5f / fabsf(uc) < reach) {
    reach = SCENE3D_TANK_WIDTH * 0.5f / fabsf(uc);
  }
  reach *= 0.95f;
  t->hitAlong = ua * reach;
  t->hitAcross = uc * reach;
  t->hitHigh = FX_HIT_HIGH;
  t->hitOut[0] = ua;
  t->hitOut[1] = uc;
  fxAerialKick(t, -ua * FX_HIT_JOLT, -uc * FX_HIT_JOLT);
}

/* A hit shown on a tank at `pos` facing `heading` (fxHitNote): the hull
 * (when it is in `out`) shudders away from it, and sparks and a small flash
 * fly out of the hull where it was hit. */
static void fxDrawHit(Scene3dEntityState *es, FxTank *t,
                      Scene3dPlacement *hull, const float pos[3],
                      float heading, Scene3dPlacement *out, int maxOut,
                      int *count, Scene3dPlacement *spare) {
  float age = es->clock - t->hitAt;
  float fx = sinf(heading), fz = -cosf(heading);
  float ox, oz, at[3];
  Scene3dPlacement *p;
  if (t->hitAt <= 0.0f || age < 0.0f || !fxMotion(es)) return;
  if (age >= FX_HIT_TIME) {
    t->hitAt = 0.0f;
    return;
  }
  if (hull != NULL) {
    float most = hull->kind == SCENE3D_MODEL_TANK_BOAT ? FX_HIT_SHUDDER_BOAT
                                                        : FX_HIT_SHUDDER;
    float swing = most * expf(-age / FX_HIT_SETTLE) * sinf(age * FX_HIT_RATE);
    bool top = t->hitOut[0] == 0.0f && t->hitOut[1] == 0.0f;
    /* Pushed away from the hit: one on the front tips it back, nose up, one
       on its right side tips it to the left; one on top bounces it. */
    hull->pitch += top ? -0.5f * swing : swing * t->hitOut[0];
    hull->roll -= top ? 0.0f : swing * t->hitOut[1];
    if (hull->kind == SCENE3D_MODEL_TANK && !es->leanInMatrix) {
      hull->param = (uint8_t)scene3dModelTankLeanParam(hull->pitch, hull->roll);
    }
  }
  at[0] = pos[0] + fx * t->hitAlong - fz * t->hitAcross;
  at[1] = pos[1] + t->hitHigh;
  at[2] = pos[2] + fz * t->hitAlong + fx * t->hitAcross;
  ox = fx * t->hitOut[0] - fz * t->hitOut[1];
  oz = fz * t->hitOut[0] + fx * t->hitOut[1];
  if (age < FX_HIT_SPARK_LIFE) {
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_SPARKS,
                (int)(age / FX_HIT_SPARK_LIFE * (float)SCENE3D_SPARK_STAGES),
                kScene3dColourPlain);
    memcpy(p->pos, at, sizeof(p->pos));
    p->heading = atan2f(ox, -oz);
    p->scale = FX_HIT_SPARK_SCALE;
  }
  if (age < FX_HIT_FLASH_TIME) {
    int stage = (int)(age / FX_HIT_FLASH_TIME *
                      (float)SCENE3D_MUZZLE_FLASH_STAGES);
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_MUZZLE_FLASH,
                stage + (fxFull(es) ? SCENE3D_FLASH_FULL : 0),
                kScene3dColourPlain);
    memcpy(p->pos, at, sizeof(p->pos));
    if (ox == 0.0f && oz == 0.0f) {
      /* Up out of the top. */
      p->heading = heading;
      p->pitch = 1.45f;
    } else {
      p->heading = atan2f(ox, -oz);
      p->pitch = 0.25f;
    }
    p->scale = FX_HIT_FLASH_SCALE;
  }
}

/* ---- birds ---- */

static Scene3dPlacement *fxPlace(Scene3dPlacement *out, int maxOut, int *count,
                                 Scene3dPlacement *spare, uint8_t kind,
                                 int param, const uint8_t rgba[4]);

/* A number made from three others, the same every time. */
static uint32_t fxHash(uint32_t a, uint32_t b, uint32_t c) {
  uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^
               (c + 0x165667B1u) * 0xC2B2AE3Du;
  h ^= h >> 15;
  h *= 0x2C1B3C6Du;
  h ^= h >> 12;
  h *= 0x297A2D39u;
  h ^= h >> 15;
  return h;
}

/* 0..1 from eight bits of a hash. */
static float fxHashUnit(uint32_t h, int shift) {
  return (float)((h >> shift) & 255u) / 255.0f;
}

/* How long a burning blast burns, and lasts with its smoke. */
static float fxBurnFire(const FxBurn *b) {
  return b->big ? FX_BIG_FIRE : FX_SHELL_FIRE;
}

static float fxBurnLife(const FxBurn *b) {
  return b->big ? FX_BIG_FIRE + FX_BIG_SMOKE : FX_SHELL_FIRE + FX_SHELL_SMOKE;
}

/* How ready a burning blast is to go: the further through its life, the
 * further from the player's tank and the more hurried, the readier. */
static float fxBurnSpent(const Scene3dEntityState *es, const FxBurn *b) {
  float spent = b->age / fxBurnLife(b) + (b->speed > 1.0f ? 1.0f : 0.0f);
  if (es->selfSeen) {
    float dx = b->pos[0] - es->selfPos[0], dz = b->pos[2] - es->selfPos[2];
    spent += 0.5f * sqrtf(dx * dx + dz * dz) / FX_COVER_NEAR;
  }
  return spent;
}

/* A blast that burns on at ultra quality from (x, ground, z), already `age`
 * seconds old. One that goes off where another began a moment ago is part of
 * it, which a big one makes big. With every slot taken, the one most ready
 * to go makes way. */
static void fxStartBurn(Scene3dEntityState *es, float x, float ground, float z,
                        bool big, bool streamers, float age,
                        const uint8_t *smoke) {
  FxBurn *b = NULL;
  float readiest = -1.0f;
  int i;
  for (i = 0; i < FX_BURNS; i++) {
    FxBurn *o = &es->burn[i];
    if (o->used && o->age < FX_BURN_AGAIN && fabsf(o->pos[0] - x) < FX_BURN_NEAR &&
        fabsf(o->pos[2] - z) < FX_BURN_NEAR) {
      if (big && !o->big) {
        o->big = true;
        o->streamers = streamers;
        o->smoke = smoke;
        o->speed = 1.0f;
      }
      return;
    }
  }
  for (i = 0; i < FX_BURNS; i++) {
    FxBurn *o = &es->burn[i];
    float spent;
    if (!o->used) {
      b = o;
      break;
    }
    spent = fxBurnSpent(es, o);
    if (spent > readiest) {
      readiest = spent;
      b = o;
    }
  }
  if (b == NULL) return;
  memset(b, 0, sizeof(*b));
  b->used = true;
  b->big = big;
  b->streamers = streamers;
  b->pos[0] = x;
  b->pos[1] = ground;
  b->pos[2] = z;
  b->age = age;
  b->speed = 1.0f;
  b->smoke = smoke;
  b->nearness = -1.0f;
  b->seed = fxHash((uint32_t)(x * 256.0f), (uint32_t)(z * 256.0f),
                   (uint32_t)(es->clock * 100.0f));
}

static bool fxBirdsOn(const Scene3dEntityState *es) {
  return fxDetail(es)->ambient != 0 && !es->birdsOff;
}

/* Whether birds are in the area of forest square (mx, my) is in. Which
 * areas hold them goes by where the area is and the clock, each area in its
 * own time; one a flock has just left holds none. */
static bool fxRoosting(const Scene3dEntityState *es, int mx, int my) {
  uint32_t ax = (uint32_t)(mx / FX_ROOST_AREA);
  uint32_t ay = (uint32_t)(my / FX_ROOST_AREA);
  float start = fxHashUnit(fxHash(ax, ay, 1u), 0) * FX_ROOST_TURN;
  uint32_t turn = (uint32_t)((es->clock + start) / FX_ROOST_TURN);
  int i;
  if (fxHash(ax, ay, turn) % 100u >= FX_ROOST_SHARE) return false;
  for (i = 0; i < FX_QUIETS; i++) {
    if (es->quiet[i].at > 0.0f && es->quiet[i].ax == ax &&
        es->quiet[i].ay == ay &&
        es->clock - es->quiet[i].at < FX_ROOST_QUIET) {
      return false;
    }
  }
  return true;
}

/* Something the player can see has happened on or by forest square
 * (mx, my), from (fromX, fromZ): if birds are there, a flock bursts up and
 * flies off away from it. With ambient life on only, in sight only, and
 * with no more than FX_FLOCKS in the air. */
static void fxScatter(Scene3dEntityState *es, const OverviewMap *om,
                      const uint8_t *heights, int mx, int my, float fromX,
                      float fromZ) {
  float x = (float)mx + 0.5f, z = (float)my + 0.5f, dx, dz;
  uint32_t seed;
  int i, slot = -1, oldest = 0;

  if (!fxBirdsOn(es) || !fxInSight(om, mx, my) || !fxRoosting(es, mx, my)) {
    return;
  }
  for (i = 0; i < FX_FLOCKS && slot < 0; i++) {
    if (!es->flock[i].used) slot = i;
  }
  if (slot < 0) return;
  seed = fxHash((uint32_t)mx, (uint32_t)my, (uint32_t)(es->clock * 60.0f));
  es->flock[slot].used = true;
  es->flock[slot].x = x;
  es->flock[slot].z = z;
  es->flock[slot].y = fxHeightAt(es, heights, x, z);
  es->flock[slot].born = es->clock;
  es->flock[slot].seed = seed;
  dx = x - fromX;
  dz = z - fromZ;
  es->flock[slot].heading = dx * dx + dz * dz > 0.01f
                                ? atan2f(dx, -dz)
                                : fxHashUnit(seed, 24) * TWO_PI_F;
  es->flock[slot].heading += (fxHashUnit(seed, 16) - 0.5f) * 1.2f;
  /* The area is empty now. */
  for (i = 1; i < FX_QUIETS; i++) {
    if (es->quiet[i].at < es->quiet[oldest].at) oldest = i;
  }
  es->quiet[oldest].ax = (uint8_t)(mx / FX_ROOST_AREA);
  es->quiet[oldest].ay = (uint8_t)(my / FX_ROOST_AREA);
  es->quiet[oldest].at = es->clock;
}

/* An explosion first seen at (x, z) on or beside forest: the forest square
 * under it, or else the nearest of the eight round it. */
static void fxScatterAt(Scene3dEntityState *es, const OverviewMap *om,
                        const uint8_t *heights, float x, float z) {
  int cx = (int)floorf(x), cz = (int)floorf(z), i, j, bx = -1, bz = -1;
  float best = 100.0f;
  if (om == NULL || !fxBirdsOn(es)) return;
  for (i = -1; i <= 1; i++) {
    for (j = -1; j <= 1; j++) {
      int mx = cx + i, my = cz + j;
      float dx = (float)mx + 0.5f - x, dz = (float)my + 0.5f - z;
      float d = (i == 0 && j == 0) ? -1.0f : dx * dx + dz * dz;
      if (mx < 0 || my < 0 || mx >= MAP_ARRAY_SIZE || my >= MAP_ARRAY_SIZE ||
          scene3dGroundKindOfTile(om->tile[mx][my]) != SCENE3D_GROUND_FOREST ||
          d >= best) {
        continue;
      }
      best = d;
      bx = mx;
      bz = my;
    }
  }
  if (bx >= 0) fxScatter(es, om, heights, bx, bz, x, z);
}

/* The birds of every flock in the air, each a placement: a few to a flock,
 * bursting up out of the trees one after another, climbing away the way
 * the flock flies, each a little its own way, wings beating, and fading out
 * at the end. */
static void fxDrawFlocks(Scene3dEntityState *es, Scene3dPlacement *out,
                         int maxOut, int *count, Scene3dPlacement *spare) {
  int i, k;
  for (i = 0; i < FX_FLOCKS; i++) {
    float age = es->clock - es->flock[i].born;
    int birds, fade = 0;
    if (!es->flock[i].used) continue;
    if (age >= FX_FLOCK_LIFE || !fxBirdsOn(es)) {
      es->flock[i].used = false;
      continue;
    }
    if (age > FX_FLOCK_LIFE - FX_FLOCK_FADE) {
      fade = 1 + (int)((age - (FX_FLOCK_LIFE - FX_FLOCK_FADE)) / FX_FLOCK_FADE *
                       (float)(SCENE3D_BIRD_FADES - 1));
      if (fade > SCENE3D_BIRD_FADES - 1) fade = SCENE3D_BIRD_FADES - 1;
    }
    birds = 4 + (int)(es->flock[i].seed % 3u);
    for (k = 0; k < birds; k++) {
      uint32_t h = fxHash(es->flock[i].seed, (uint32_t)k, 7u);
      float a = age - 0.25f * fxHashUnit(h, 0);
      float turn = es->flock[i].heading +
                   ((float)k - (float)(birds - 1) * 0.5f) * 0.20f +
                   (fxHashUnit(h, 8) - 0.5f) * 0.25f;
      float speed = 1.3f + 0.6f * fxHashUnit(h, 16);
      float sx = (fxHashUnit(h, 24) - 0.5f) * 0.6f;
      float sz = (fxHashUnit(h, 4) - 0.5f) * 0.6f;
      float run, beat;
      Scene3dPlacement *p;
      if (a < 0.0f) continue;
      /* Slow off the branch, then at its own speed. */
      run = speed * a * a / (a + 0.35f);
      beat = a * FX_BIRD_FLAP + fxHashUnit(h, 12);
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_BIRD,
                  ((int)(beat * (float)SCENE3D_BIRD_FLAPS) % SCENE3D_BIRD_FLAPS) +
                      SCENE3D_BIRD_FLAPS * fade,
                  kScene3dColourPlain);
      p->pos[0] = es->flock[i].x + sx + sinf(turn) * run;
      p->pos[1] = es->flock[i].y + FX_FLOCK_UP +
                  1.1f * (1.0f - expf(-2.5f * a)) + 0.35f * a +
                  0.04f * sinf(a * 5.0f + (float)k);
      p->pos[2] = es->flock[i].z + sz - cosf(turn) * run;
      p->heading = turn;
      p->pitch = 0.25f;
    }
  }
}

/* ---- life about the water ----
 *
 * With ambient life on the view makes up a little life of its own round
 * the player's tank: now and then a bubble coming up in a swamp, a pair of
 * gulls wheeling over the sea off a coast, and a few ducks sitting on a
 * river, which fly off when something goes off near them or a tank comes
 * close. Where each is and when is worked out afresh at every build from the
 * square or area it is on and the clock, so the same place at the same time
 * shows the same whatever the camera does, and it is drawn only on squares
 * the player can see. None of it stands for anything in the game: it comes
 * and goes by the clock, and answers only explosions and tanks in the
 * lists. */

static bool fxAmbientOn(const Scene3dEntityState *es) {
  return fxDetail(es)->ambient != 0;
}

/* The kind of ground on square (mx, my), unseen off the map. */
static Scene3dGroundKind fxKindOn(const OverviewMap *om, int mx, int my) {
  if (mx < 0 || my < 0 || mx >= MAP_ARRAY_SIZE || my >= MAP_ARRAY_SIZE) {
    return SCENE3D_GROUND_UNSEEN;
  }
  return scene3dGroundKindOfTile(om->tile[mx][my]);
}

/* Where life is looked for round: the player's tank, where it was last
 * listed, or else the eye, as it was when the clock last moved. */
static bool fxAmbientCentre(Scene3dEntityState *es, float *cx, float *cz) {
  if (es->selfSeen) {
    es->haveCentre = true;
    es->centre[0] = es->selfPos[0];
    es->centre[1] = es->selfPos[2];
  }
  if (es->haveCentre) {
    *cx = es->centre[0];
    *cz = es->centre[1];
    return true;
  }
  if (es->eyeKnown) {
    if (!es->eyeCentreHeld || es->clock != es->eyeCentreAt) {
      es->eyeCentreHeld = true;
      es->eyeCentre[0] = es->eye[0];
      es->eyeCentre[1] = es->eye[2];
      es->eyeCentreAt = es->clock;
    }
    *cx = es->eyeCentre[0];
    *cz = es->eyeCentre[1];
    return true;
  }
  return false;
}

/* The turn of `length` seconds that the place (ax, ay) is in, each place's
 * turns starting at a time of its own: its number, counted round within
 * FX_CLOCK_WRAP so that it stays the same as the clock is taken back, and
 * the clock when it began. */
static uint32_t fxAreaTurn(const Scene3dEntityState *es, uint32_t ax,
                           uint32_t ay, uint32_t salt, float length,
                           float *began) {
  float start = fxHashUnit(fxHash(ax, ay, salt), 0) * length;
  float n = floorf((es->clock + start) / length);
  uint32_t turns = (uint32_t)(FX_CLOCK_WRAP / length + 0.5f);
  *began = n * length - start;
  return (uint32_t)n % turns;
}

/* Keeps the `keep` nearest of what is offered in best[], by d. */
typedef struct FxNearest {
  float    x, z, d, began;
  float    ring; /* a swamp bubble's ring's reach */
  uint32_t seed;
  int      ax, ay;
} FxNearest;

static int fxKeepNearest(FxNearest *best, int have, int keep,
                         const FxNearest *offer) {
  int i, worst = 0;
  if (have < keep) {
    best[have] = *offer;
    return have + 1;
  }
  for (i = 1; i < have; i++) {
    if (best[i].d > best[worst].d) worst = i;
  }
  if (offer->d < best[worst].d) best[worst] = *offer;
  return have;
}

/* How the swamp's water is drawn, for scene3d_swamp.h. */
static void fxSwampLook(const Scene3dEntityState *es, Scene3dSwampLook *look) {
  look->miniature = es->miniature;
  look->images = es->swampImages;
  look->water = es->swampSide > 0 ? es->swampWater : NULL;
  look->side = es->swampSide;
  look->repeat = es->swampRepeat;
}

/* ---- settling: a tank down in swamp water and up on rubble ---- */

/* The tops of what lies on rubble square (mx, my) as its ground is built
 * now: kept from the last time, or built once more where anything it is
 * built from has changed since (scene3dGroundRubbleKeyIn). */
static const uint8_t (*fxRubbleTops(Scene3dEntityState *es,
                                    const OverviewMap *om,
                                    const uint8_t *heights, int mx,
                                    int my))[SCENE3D_SETTLE_GRID] {
  uint32_t key = scene3dGroundRubbleKeyIn(es->ground, om, heights, mx, my) ^
                 es->swampGen * 2654435761u;
  int i;
  for (i = 0; i < FX_RUBBLE_KEPT; i++) {
    if (es->rubble[i].used && es->rubble[i].mx == mx &&
        es->rubble[i].my == my) {
      break;
    }
  }
  if (i == FX_RUBBLE_KEPT) {
    i = es->rubbleNext;
    es->rubbleNext = (i + 1) % FX_RUBBLE_KEPT;
  } else if (es->rubble[i].key == key) {
    return (const uint8_t (*)[SCENE3D_SETTLE_GRID])es->rubble[i].tops;
  }
  es->rubble[i].used = true;
  es->rubble[i].mx = (int16_t)mx;
  es->rubble[i].my = (int16_t)my;
  es->rubble[i].key = key;
  scene3dGroundRubbleTopsIn(es->ground, om, heights, mx, my,
                            es->rubble[i].tops);
  return (const uint8_t (*)[SCENE3D_SETTLE_GRID])es->rubble[i].tops;
}

/* The rubble squares a tank's points have read this build, and a copy of
 * their tops (the kept ones may be built over for another square before
 * the tank is done): a tank lies over four squares at most. */
#define FX_SETTLE_SQUARES 4
typedef struct FxSettleRead {
  int count;
  int mx[FX_SETTLE_SQUARES], my[FX_SETTLE_SQUARES];
  uint8_t tops[FX_SETTLE_SQUARES][SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID];
} FxSettleRead;

/* How high what lies on the rubble at (x, z) lifts a tank's track there
 * (scene3dSettleLift), 0 off rubble; a base's top lifts it the same way
 * with BaseRise On (es->baseRise). */
static float fxRubbleAt(Scene3dEntityState *es, const OverviewMap *om,
                        const uint8_t *heights, float x, float z,
                        FxSettleRead *read) {
  int mx = (int)floorf(x), my = (int)floorf(z), k;
  Scene3dGroundKind kind = fxKindOn(om, mx, my);
  if (kind != SCENE3D_GROUND_RUBBLE &&
      !(kind == SCENE3D_GROUND_BASE && es->baseRise)) {
    return 0.0f;
  }
  for (k = 0; k < read->count; k++) {
    if (read->mx[k] == mx && read->my[k] == my) break;
  }
  if (k == read->count) {
    if (k == FX_SETTLE_SQUARES) k = FX_SETTLE_SQUARES - 1;
    else read->count++;
    read->mx[k] = mx;
    read->my[k] = my;
    memcpy(read->tops[k], fxRubbleTops(es, om, heights, mx, my),
           sizeof(read->tops[k]));
  }
  return scene3dSettleLift(scene3dSettleTopAt(
      (const uint8_t (*)[SCENE3D_SETTLE_GRID])read->tops[k], x - (float)mx,
      z - (float)my));
}

/* How far a tank's track at (x, z) is moved by what is under it: down by
 * the swamp's water, up on the pieces lying on rubble, 0 on any other
 * ground. */
static float fxSettleAt(Scene3dEntityState *es, const OverviewMap *om,
                        const uint8_t *heights, float x, float z,
                        FxSettleRead *read) {
  int mx = (int)floorf(x), my = (int)floorf(z);
  Scene3dGroundKind kind = fxKindOn(om, mx, my);
  if (kind == SCENE3D_GROUND_SWAMP) {
    Scene3dGroundKind kinds[3][3];
    Scene3dSwampLook look;
    int dx, dz;
    for (dz = -1; dz <= 1; dz++) {
      for (dx = -1; dx <= 1; dx++) {
        kinds[dz + 1][dx + 1] = fxKindOn(om, mx + dx, my + dz);
      }
    }
    fxSwampLook(es, &look);
    return -SCENE3D_SETTLE_DIP *
           scene3dSwampWaterAt(&look, (const Scene3dGroundKind (*)[3])kinds,
                               mx, my, x, z, 0.0f);
  }
  return fxRubbleAt(es, om, heights, x, z, read);
}

/* Sends a small ring out on the swamp's water where a track of the tank at
 * p goes into it or comes out of it as it drives (scene3dSettleRings), with
 * the rings the water's other rings are had with; on the tank's first
 * build, after a gap or with the fewest effects it only notes where its
 * tracks are. */
static void fxSettleRings(Scene3dEntityState *es, const uint8_t *heights,
                          const Scene3dPlacement *p,
                          const float moved[SCENE3D_SETTLE_POINTS], float dt,
                          bool effects) {
  float fx = sinf(p->heading), fz = -cosf(p->heading);
  float rx = cosf(p->heading), rz = sinf(p->heading);
  FxTank *t;
  unsigned rings;
  int i;
  if (p->playerNum >= MAX_TANKS) return;
  t = &es->tank[p->playerNum];
  if (!effects || es->gap || !t->seen || fxFewEffects(es)) {
    t->rings.known = false;
  } else {
    float dx = p->pos[0] - t->ringX, dz = p->pos[2] - t->ringZ;
    rings = scene3dSettleRings(&t->rings, moved, sqrtf(dx * dx + dz * dz),
                               dt);
    for (i = 0; i < SCENE3D_SETTLE_POINTS && rings != 0u; i++) {
      float along, across, x, z;
      FxSpot *r;
      if ((rings & (1u << i)) == 0u) continue;
      scene3dSettlePoint(i, &along, &across);
      x = p->pos[0] + fx * along + rx * across;
      z = p->pos[2] + fz * along + rz * across;
      r = fxRingSlot(es, x, fxHeightAt(es, heights, x, z), z, true);
      if (r == NULL) break;
      r->scale = SCENE3D_SETTLE_RING_SIZE;
      r->life = SCENE3D_SETTLE_RING_LIFE;
    }
  }
  t->ringX = p->pos[0];
  t->ringZ = p->pos[2];
}

/* Lets a tank on land down into the swamp's water under its tracks and up
 * onto the rubble, pitching and rolling it the more where one end or one
 * side is (scene3d_settle.h): eased from build to build, so that time
 * standing still moves nothing, and taken whole where the tank is new to
 * the lists or the builds were too far apart to compare, and held clear of
 * what lies under its tracks and belly. Its barrel, muzzle,
 * shadow and the rest are worked out from the placement after this. */
static void fxSettle(Scene3dEntityState *es, const OverviewMap *om,
                     const uint8_t *heights, Scene3dPlacement *p, float dt,
                     bool effects) {
  float fx = sinf(p->heading), fz = -cosf(p->heading);
  float rx = cosf(p->heading), rz = sinf(p->heading);
  float moved[SCENE3D_SETTLE_POINTS], want[3] = { 0.0f, 0.0f, 0.0f };
  float need[SCENE3D_SETTLE_CLEAR_POINTS];
  float held[3], *now = held;
  FxSettleRead read;
  bool any = false, rubble = false;
  int i;
  if (om == NULL) return;
  read.count = 0;
  for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
    float along, across;
    scene3dSettlePoint(i, &along, &across);
    moved[i] = fxSettleAt(es, om, heights,
                          p->pos[0] + fx * along + rx * across,
                          p->pos[2] + fz * along + rz * across, &read);
    any = any || moved[i] != 0.0f;
  }
  /* What lies under the tracks and the belly: where any of it is on
     rubble, the hull rests on that (the ground round it holding the
     tracks up); elsewhere it sits into the swamp. */
  for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
    float along, across, bottom;
    scene3dSettleClearPoint(i, &along, &across, &bottom);
    need[i] = fxRubbleAt(es, om, heights,
                         p->pos[0] + fx * along + rx * across,
                         p->pos[2] + fz * along + rz * across, &read);
    rubble = rubble || need[i] > 0.0f;
    need[i] -= bottom;
  }
  if (rubble) {
    scene3dSettleRest(need, want);
  } else if (any) {
    scene3dSettleFit(moved, want);
  }
  fxSettleRings(es, heights, p, moved, dt, effects);
  if (p->playerNum < MAX_TANKS) now = es->tank[p->playerNum].settle;
  if (now == held || !effects || es->gap || !es->tank[p->playerNum].seen) {
    memcpy(now, want, sizeof(want));
  } else {
    scene3dSettleEase(now, want, dt);
  }
  /* However the easing lags, nothing on the rubble shows through the
     tracks or the belly; the hull eases down from there. A pause holds
     it. */
  if (rubble && (dt > 0.0f || now == held || !effects || es->gap ||
                 !es->tank[p->playerNum].seen)) {
    scene3dSettleClear(need, now);
  }
  p->pos[1] += now[0];
  p->pitch += now[1];
  p->roll += now[2];
  if (p->pitch > SCENE3D_TANK_LEAN_MAX) p->pitch = SCENE3D_TANK_LEAN_MAX;
  if (p->pitch < -SCENE3D_TANK_LEAN_MAX) p->pitch = -SCENE3D_TANK_LEAN_MAX;
  if (p->roll > SCENE3D_TANK_LEAN_MAX) p->roll = SCENE3D_TANK_LEAN_MAX;
  if (p->roll < -SCENE3D_TANK_LEAN_MAX) p->roll = -SCENE3D_TANK_LEAN_MAX;
}

bool scene3dEntitiesSwampBubblesIn(Scene3dEntityState *state,
                                   const OverviewMap *om, int mx, int my) {
  Scene3dEntityState *es = fxOf(state);
  Scene3dGroundKind kinds[3][3];
  Scene3dSwampLook look;
  float spot[1][2], reach;
  int dx, dz;
  if (fxKindOn(om, mx, my) != SCENE3D_GROUND_SWAMP) return false;
  for (dz = -1; dz <= 1; dz++) {
    for (dx = -1; dx <= 1; dx++) {
      kinds[dz + 1][dx + 1] = fxKindOn(om, mx + dx, my + dz);
    }
  }
  fxSwampLook(es, &look);
  return scene3dSwampFindWater(&look, kinds, mx, my, spot, 1, &reach) > 0;
}

/* Where on swamp square (mx, my) the bubble of the turn whose hash is h comes
 * up, and how far its ring may spread: the first of AMB_BUBBLE_TRIES places
 * of the turn's own that is open water as the swamp is drawn there
 * (scene3dSwampOpenWater), with the full ring; or, where none is, one of the
 * square's places that takes the widest ring its water has room for
 * (scene3dSwampFindWater). False on a square that shows no water, or whose
 * skin's swamp image says nothing of its water. */
static bool fxBubbleSpot(Scene3dEntityState *es, const OverviewMap *om,
                         int mx, int my, uint32_t h, float *x, float *z,
                         float *reach) {
  Scene3dGroundKind kinds[3][3];
  Scene3dSwampLook look;
  uint32_t from = fxHash(es->swampGen, es->miniature ? 1u : 0u, 3301u);
  int i, dx, dz, slot;
  bool found = false;
  for (dz = -1; dz <= 1; dz++) {
    for (dx = -1; dx <= 1; dx++) {
      kinds[dz + 1][dx + 1] = fxKindOn(om, mx + dx, my + dz);
      from = fxHash(from, (uint32_t)kinds[dz + 1][dx + 1], 3307u);
    }
  }
  for (i = 0; i < es->bubbleKeptCount; i++) {
    if (es->bubbleKept[i].mx == mx && es->bubbleKept[i].my == my &&
        es->bubbleKept[i].h == h && es->bubbleKept[i].from == from) {
      *x = es->bubbleKept[i].x;
      *z = es->bubbleKept[i].z;
      *reach = es->bubbleKept[i].reach;
      return es->bubbleKept[i].found;
    }
  }
  fxSwampLook(es, &look);
  for (i = 0; i < AMB_BUBBLE_TRIES; i++) {
    uint32_t t = fxHash(h, (uint32_t)i, 6151u);
    float tx = (float)mx + AMB_BUBBLE_INSET +
               (1.0f - 2.0f * AMB_BUBBLE_INSET) *
                   (float)(t & 0xFFFFu) / 65535.0f;
    float tz = (float)my + AMB_BUBBLE_INSET +
               (1.0f - 2.0f * AMB_BUBBLE_INSET) *
                   (float)(t >> 16) / 65535.0f;
    if (scene3dSwampOpenWater(&look, kinds, mx, my, tx, tz)) {
      *x = tx;
      *z = tz;
      *reach = SCENE3D_SWAMP_OPEN_REACH;
      found = true;
      break;
    }
  }
  if (!found) {
    for (i = 0; i < es->roomCount; i++) {
      if (es->room[i].mx == mx && es->room[i].my == my &&
          es->room[i].from == from) {
        break;
      }
    }
    if (i == es->roomCount) {
      i = es->roomCount < AMB_ROOMS ? es->roomCount++ : es->roomNext;
      es->roomNext = (i + 1) % AMB_ROOMS;
      es->room[i].mx = mx;
      es->room[i].my = my;
      es->room[i].from = from;
      es->room[i].count = (uint8_t)scene3dSwampFindWater(
          &look, kinds, mx, my, es->room[i].spot, AMB_ROOM_SPOTS,
          &es->room[i].reach);
    }
    if (es->room[i].count > 0) {
      int at = (int)(fxHash(h, 0u, 6163u) % es->room[i].count);
      *x = es->room[i].spot[at][0];
      *z = es->room[i].spot[at][1];
      *reach = es->room[i].reach;
      found = true;
    }
  }
  slot = es->bubbleKeptCount < AMB_BUBBLE_KEPT ? es->bubbleKeptCount++
                                               : es->bubbleKeptNext;
  es->bubbleKeptNext = (slot + 1) % AMB_BUBBLE_KEPT;
  es->bubbleKept[slot].mx = mx;
  es->bubbleKept[slot].my = my;
  es->bubbleKept[slot].h = h;
  es->bubbleKept[slot].from = from;
  es->bubbleKept[slot].found = found;
  es->bubbleKept[slot].x = found ? *x : 0.0f;
  es->bubbleKept[slot].z = found ? *z : 0.0f;
  es->bubbleKept[slot].reach = found ? *reach : 0.0f;
  return found;
}

/* Bubbles in the swamps round (cx, cz): each swamp square in sight has a
 * turn of AMB_BUBBLE_EVERY seconds, in a few in ten thousand of which
 * (AMB_BUBBLE_ODDS_*) a bubble comes up at a time of the turn's own, from a
 * place on the square's standing water (fxBubbleSpot), if it shows any.
 * It swells over AMB_BUBBLE_SWELL seconds, bursts, and leaves a small ring
 * spreading, smaller on a pool with less room. The nearest AMB_BUBBLES_MAX
 * are drawn. */
static void fxDrawBubbles(Scene3dEntityState *es, const OverviewMap *om,
                          const uint8_t *heights, float cx, float cz,
                          Scene3dPlacement *out, int maxOut, int *count,
                          Scene3dPlacement *spare) {
  FxNearest best[AMB_BUBBLES_MAX];
  int have = 0, mx, my, i;
  int fromX = (int)floorf(cx), fromZ = (int)floorf(cz);
  uint32_t odds = (es->swampImages & (1u << SCENE3D_SURFACE_SWAMP)) != 0
                      ? AMB_BUBBLE_ODDS_MASK
                  : es->miniature ? AMB_BUBBLE_ODDS_MINIATURE
                                  : AMB_BUBBLE_ODDS_BUILT_IN;
  for (my = fromZ - AMB_REACH; my <= fromZ + AMB_REACH; my++) {
    for (mx = fromX - AMB_REACH; mx <= fromX + AMB_REACH; mx++) {
      FxNearest offer;
      uint32_t h, turn;
      float began, at, age;
      if (!fxInSight(om, mx, my) ||
          fxKindOn(om, mx, my) != SCENE3D_GROUND_SWAMP ||
          (om->flags[mx][my] & OVERVIEW_F_MINE) != 0) {
        continue;
      }
      turn = fxAreaTurn(es, (uint32_t)mx, (uint32_t)my, 41u, AMB_BUBBLE_EVERY,
                        &began);
      h = fxHash((uint32_t)mx, (uint32_t)my, turn + 4099u);
      if (h % 10000u >= odds) continue;
      at = began + fxHashUnit(h, 10) *
                       (AMB_BUBBLE_EVERY - AMB_BUBBLE_SWELL - AMB_BUBBLE_RING);
      age = es->clock - at;
      if (age < 0.0f || age >= AMB_BUBBLE_SWELL + AMB_BUBBLE_RING) continue;
      if (!fxBubbleSpot(es, om, mx, my, h, &offer.x, &offer.z, &offer.ring)) {
        continue;
      }
      offer.d = (offer.x - cx) * (offer.x - cx) + (offer.z - cz) * (offer.z - cz);
      offer.began = age;
      offer.seed = h;
      offer.ax = mx;
      offer.ay = my;
      have = fxKeepNearest(best, have, AMB_BUBBLES_MAX, &offer);
    }
  }
  for (i = 0; i < have; i++) {
    float age = best[i].began;
    float y = fxHeightAt(es, heights, best[i].x, best[i].z);
    Scene3dPlacement *p;
    if (age < AMB_BUBBLE_SWELL) {
      float part = age / AMB_BUBBLE_SWELL;
      int stage = (int)(part * (float)SCENE3D_BUBBLE_STAGES);
      if (stage > SCENE3D_BUBBLE_STAGES - 1) stage = SCENE3D_BUBBLE_STAGES - 1;
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_RIPPLE,
                  SCENE3D_RIPPLE_BUBBLE + stage, kScene3dColourPlain);
      p->pos[0] = best[i].x;
      p->pos[1] = y + 0.002f;
      p->pos[2] = best[i].z;
      p->scale = AMB_BUBBLE_SIZE * (0.55f + 0.45f * part);
    } else {
      float part = (age - AMB_BUBBLE_SWELL) / AMB_BUBBLE_RING;
      float spread = 1.0f - (1.0f - part) * (1.0f - part);
      int stage = (int)(part * (float)SCENE3D_RIPPLE_STAGES);
      if (stage > SCENE3D_RIPPLE_STAGES - 1) stage = SCENE3D_RIPPLE_STAGES - 1;
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_RIPPLE,
                  SCENE3D_RIPPLE_GENTLE + stage, kScene3dColourPlain);
      p->pos[0] = best[i].x;
      p->pos[1] = y + 0.006f;
      p->pos[2] = best[i].z;
      p->heading = fxHashUnit(best[i].seed, 2) * TWO_PI_F;
      p->scale = AMB_BUBBLE_RINGS * (best[i].ring / SCENE3D_SWAMP_OPEN_REACH) *
                 (0.3f + 0.7f * spread);
    }
  }
}

/* Whether square (mx, my) is open sea a gull may wheel over: in sight, deep
 * sea all round, with land the player has seen within AMB_GULL_COAST
 * squares. */
static bool fxGullSea(const OverviewMap *om, int mx, int my) {
  int i, j;
  bool land = false;
  if (!fxInSight(om, mx, my)) return false;
  for (j = -AMB_GULL_COAST; j <= AMB_GULL_COAST; j++) {
    for (i = -AMB_GULL_COAST; i <= AMB_GULL_COAST; i++) {
      Scene3dGroundKind kind = fxKindOn(om, mx + i, my + j);
      if (i >= -1 && i <= 1 && j >= -1 && j <= 1) {
        if (kind != SCENE3D_GROUND_DEEP_SEA) return false;
      } else if (kind != SCENE3D_GROUND_UNSEEN && !isWaterKind(kind) &&
                 kind != SCENE3D_GROUND_BOAT) {
        land = true;
      }
    }
  }
  return land;
}

/* Gulls over the sea round (cx, cz): of the areas AMB_GULL_AREA squares
 * across, AMB_GULL_SHARE in a hundred have a pair (now and then three) in
 * each turn of AMB_GULL_TURN seconds, wheeling high over a square of open
 * sea near a coast, fading in and out at the turn's ends. The nearest
 * AMB_GULL_GROUPS are drawn; none within AMB_GULL_KEEP of the player's tank
 * or over a square out of sight. */
static void fxDrawGulls(Scene3dEntityState *es, const OverviewMap *om,
                        const uint8_t *heights, float cx, float cz,
                        Scene3dPlacement *out, int maxOut, int *count,
                        Scene3dPlacement *spare) {
  FxNearest best[AMB_GULL_GROUPS];
  int have = 0, ax, ay, i, k;
  int a0 = (int)floorf((cx - (float)AMB_REACH) / (float)AMB_GULL_AREA);
  int a1 = (int)floorf((cx + (float)AMB_REACH) / (float)AMB_GULL_AREA);
  int b0 = (int)floorf((cz - (float)AMB_REACH) / (float)AMB_GULL_AREA);
  int b1 = (int)floorf((cz + (float)AMB_REACH) / (float)AMB_GULL_AREA);
  for (ay = b0 < 0 ? 0 : b0; ay <= b1; ay++) {
    for (ax = a0 < 0 ? 0 : a0; ax <= a1; ax++) {
      FxNearest offer;
      float began;
      uint32_t turn = fxAreaTurn(es, (uint32_t)ax, (uint32_t)ay, 53u,
                                 AMB_GULL_TURN, &began);
      uint32_t h = fxHash((uint32_t)ax, (uint32_t)ay, turn + 8191u);
      int mx = ax * AMB_GULL_AREA + (int)((h >> 8) % (uint32_t)AMB_GULL_AREA);
      int my = ay * AMB_GULL_AREA + (int)((h >> 16) % (uint32_t)AMB_GULL_AREA);
      if (h % 100u >= AMB_GULL_SHARE || !fxGullSea(om, mx, my)) continue;
      offer.x = (float)mx + 0.5f;
      offer.z = (float)my + 0.5f;
      offer.d = (offer.x - cx) * (offer.x - cx) + (offer.z - cz) * (offer.z - cz);
      offer.began = began;
      offer.seed = h;
      offer.ax = ax;
      offer.ay = ay;
      have = fxKeepNearest(best, have, AMB_GULL_GROUPS, &offer);
    }
  }
  for (i = 0; i < have; i++) {
    float age = es->clock - best[i].began;
    float y = fxHeightAt(es, heights, best[i].x, best[i].z) +
              fxWaterLevelAt(es, om, best[i].x, best[i].z) + AMB_GULL_HEIGHT;
    float ends = age < AMB_GULL_FADE ? 1.0f - age / AMB_GULL_FADE
                 : age > AMB_GULL_TURN - AMB_GULL_FADE
                     ? (age - (AMB_GULL_TURN - AMB_GULL_FADE)) / AMB_GULL_FADE
                     : 0.0f;
    int gulls = 2 + ((best[i].seed >> 24) % 3u == 0u ? 1 : 0);
    for (k = 0; k < gulls; k++) {
      uint32_t hk = fxHash(best[i].seed, (uint32_t)k, 29u);
      float way = ((hk >> 1) & 1u) != 0u ? 1.0f : -1.0f;
      float radius = 1.1f + 0.7f * fxHashUnit(hk, 8);
      float rate = way * (0.28f + 0.14f * fxHashUnit(hk, 16));
      float angle = fxHashUnit(hk, 24) * TWO_PI_F + age * rate;
      float x = best[i].x + cosf(angle) * radius;
      float z = best[i].z + sinf(angle) * radius;
      float dx = x - cx, dz = z - cz;
      float apart = sqrtf(dx * dx + dz * dz);
      float faded = ends, glide;
      int flap = 1, fade;
      Scene3dPlacement *p;
      if (apart < AMB_GULL_KEEP ||
          !fxInSight(om, (int)floorf(x), (int)floorf(z))) {
        continue;
      }
      if (apart < AMB_GULL_KEEP + 1.5f) {
        float close = 1.0f - (apart - AMB_GULL_KEEP) / 1.5f;
        if (close > faded) faded = close;
      }
      fade = (int)(faded * (float)(SCENE3D_BIRD_FADES - 1) + 0.5f);
      /* They glide, and now and then beat their wings a few times. */
      glide = sinf(age * 0.9f + (float)k * 2.1f + fxHashUnit(hk, 4) * 6.0f);
      if (glide > 0.6f) {
        flap = (int)(age * FX_BIRD_FLAP * 0.7f * (float)SCENE3D_BIRD_FLAPS) %
               SCENE3D_BIRD_FLAPS;
      }
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_BIRD,
                  SCENE3D_BIRD_GULL + flap + SCENE3D_BIRD_FLAPS * fade,
                  kScene3dColourPlain);
      p->pos[0] = x;
      p->pos[1] = y + 0.25f * fxHashUnit(hk, 12) + 0.06f * sinf(age * 0.7f + (float)k);
      p->pos[2] = z;
      /* Along the circle: forward is (sin, -cos) of the heading. */
      p->heading = atan2f(-sinf(angle) * way, -cosf(angle) * way);
      p->roll = -0.35f * way;
    }
  }
}

/* Whether square (mx, my) is calm river ducks may sit on: river, with no
 * mine the player knows of, and no deep sea beside it. */
static bool fxCalmRiver(const OverviewMap *om, int mx, int my) {
  int i, j;
  if (fxKindOn(om, mx, my) != SCENE3D_GROUND_RIVER ||
      (om->flags[mx][my] & OVERVIEW_F_MINE) != 0) {
    return false;
  }
  for (j = -1; j <= 1; j++) {
    for (i = -1; i <= 1; i++) {
      if (fxKindOn(om, mx + i, my + j) == SCENE3D_GROUND_DEEP_SEA) return false;
    }
  }
  return true;
}

/* The ducks of the area of river (ax, ay), AMB_DUCK_AREA squares across, in
 * its turn of AMB_DUCK_TURN seconds: AMB_DUCK_SHARE in a hundred areas have
 * them, sitting at a place of the turn's own on calm river. Gives where,
 * when the turn began and its seed; false for none. */
static bool fxDuckSpot(const Scene3dEntityState *es, const OverviewMap *om,
                       int ax, int ay, FxNearest *spot) {
  float began;
  uint32_t turn, h;
  int k;
  if (ax < 0 || ay < 0) return false;
  turn = fxAreaTurn(es, (uint32_t)ax, (uint32_t)ay, 67u, AMB_DUCK_TURN, &began);
  h = fxHash((uint32_t)ax, (uint32_t)ay, turn + 12289u);
  if (h % 100u >= AMB_DUCK_SHARE) return false;
  for (k = 0; k < 4; k++) {
    uint32_t hk = fxHash(h, (uint32_t)k, 3u);
    int mx = ax * AMB_DUCK_AREA + (int)(hk % (uint32_t)AMB_DUCK_AREA);
    int my = ay * AMB_DUCK_AREA + (int)((hk >> 8) % (uint32_t)AMB_DUCK_AREA);
    if (!fxCalmRiver(om, mx, my)) continue;
    spot->x = (float)mx + 0.3f + 0.4f * fxHashUnit(hk, 16);
    spot->z = (float)my + 0.3f + 0.4f * fxHashUnit(hk, 24);
    spot->began = began;
    spot->seed = hk;
    spot->ax = ax;
    spot->ay = ay;
    return true;
  }
  return false;
}

/* The slot of the record of the area's ducks being scared off that still
 * keeps them away from a turn that began at `began`, or -1: one made in that
 * turn, or less than AMB_DUCK_QUIET seconds ago. */
static int fxDuckGone(const Scene3dEntityState *es, int ax, int ay,
                      float began) {
  int i;
  for (i = 0; i < AMB_DUCKS_GONE; i++) {
    if (es->duckGone[i].at > 0.0f && es->duckGone[i].ax == (uint8_t)ax &&
        es->duckGone[i].ay == (uint8_t)ay &&
        (es->duckGone[i].at >= began ||
         es->clock - es->duckGone[i].at < AMB_DUCK_QUIET)) {
      return i;
    }
  }
  return -1;
}

/* The area's ducks are scared off from (fromX, fromZ). */
static void fxDuckScare(Scene3dEntityState *es, int ax, int ay, float fromX,
                        float fromZ) {
  int i, slot = 0;
  for (i = 1; i < AMB_DUCKS_GONE; i++) {
    if (es->duckGone[i].at < es->duckGone[slot].at) slot = i;
  }
  es->duckGone[slot].ax = (uint8_t)ax;
  es->duckGone[slot].ay = (uint8_t)ay;
  es->duckGone[slot].at = es->clock;
  es->duckGone[slot].fromX = fromX;
  es->duckGone[slot].fromZ = fromZ;
}

/* Whether the area's ducks are on the water, or coming down onto it, now. */
static bool fxDucksDown(const Scene3dEntityState *es, const FxNearest *spot) {
  return fxDuckGone(es, spot->ax, spot->ay, spot->began) < 0 &&
         es->clock - spot->began < AMB_DUCK_TURN - AMB_DUCK_FLY;
}

/* An explosion first seen at (x, z): ducks on the water within
 * AMB_DUCK_STARTLE of it fly off away from it. */
static void fxDucksStartle(Scene3dEntityState *es, const OverviewMap *om,
                           float x, float z) {
  int a0 = (int)floorf((x - AMB_DUCK_STARTLE) / (float)AMB_DUCK_AREA);
  int a1 = (int)floorf((x + AMB_DUCK_STARTLE) / (float)AMB_DUCK_AREA);
  int b0 = (int)floorf((z - AMB_DUCK_STARTLE) / (float)AMB_DUCK_AREA);
  int b1 = (int)floorf((z + AMB_DUCK_STARTLE) / (float)AMB_DUCK_AREA);
  int ax, ay;
  if (om == NULL || !fxAmbientOn(es) || es->birdsOff || es->ducksHidden) {
    return;
  }
  for (ay = b0; ay <= b1; ay++) {
    for (ax = a0; ax <= a1; ax++) {
      FxNearest spot;
      float dx, dz;
      if (!fxDuckSpot(es, om, ax, ay, &spot) || !fxDucksDown(es, &spot)) {
        continue;
      }
      dx = spot.x - x;
      dz = spot.z - z;
      if (dx * dx + dz * dz <= AMB_DUCK_STARTLE * AMB_DUCK_STARTLE) {
        fxDuckScare(es, ax, ay, x, z);
      }
    }
  }
}

/* One duck's flight `t` seconds after taking off from (x, y, z) the way
 * (wx, wz), climbing and fading out at the end; coming in to land is the
 * same flown backwards. */
static void fxDuckFlying(const OverviewMap *om, float x, float y, float z,
                         float wx, float wz, float t, bool landing,
                         uint32_t seed,
                         Scene3dPlacement *out, int maxOut, int *count,
                         Scene3dPlacement *spare) {
  float length = landing ? AMB_DUCK_LAND : AMB_DUCK_FLY;
  float run = 2.4f * t * t / (t + 0.5f);
  float px = x + wx * run, pz = z + wz * run;
  int fade = 0, flap;
  Scene3dPlacement *p;
  if (t < 0.0f || !fxInSight(om, (int)floorf(px), (int)floorf(pz))) return;
  if (t > length * 0.55f) {
    fade = (int)((t - length * 0.55f) / (length * 0.45f) *
                 (float)SCENE3D_BIRD_FADES);
    if (fade > SCENE3D_BIRD_FADES - 1) fade = SCENE3D_BIRD_FADES - 1;
  }
  flap = (int)(t * AMB_DUCK_FLAP * (float)SCENE3D_BIRD_FLAPS +
               fxHashUnit(seed, 6) * 4.0f) %
         SCENE3D_BIRD_FLAPS;
  p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_BIRD,
              SCENE3D_BIRD_DUCK + flap + SCENE3D_BIRD_FLAPS * fade,
              kScene3dColourPlain);
  p->pos[0] = px;
  p->pos[1] = y + 0.03f + 1.1f * (1.0f - expf(-1.6f * t)) + 0.12f * t;
  p->pos[2] = pz;
  p->heading = landing ? atan2f(-wx, wz) : atan2f(wx, -wz);
  p->pitch = landing ? -0.15f : 0.30f;
}

/* Ducks on the rivers round (cx, cz): the nearest AMB_DUCK_GROUPS areas
 * with ducks, two to four of them, coming down at the turn's start, sitting
 * and turning slowly, and flying off at its end, or at once when a listed
 * tank comes within AMB_DUCK_SHY of them (fxDucksStartle does it for an
 * explosion). Drawn on squares in sight only. */
static void fxDrawDucks(Scene3dEntityState *es, const OverviewMap *om,
                        const uint8_t *heights, float cx, float cz,
                        Scene3dPlacement *out, int maxOut, int *count,
                        Scene3dPlacement *spare) {
  FxNearest best[AMB_DUCK_GROUPS];
  int have = 0, ax, ay, i, k;
  int a0 = (int)floorf((cx - (float)AMB_REACH) / (float)AMB_DUCK_AREA);
  int a1 = (int)floorf((cx + (float)AMB_REACH) / (float)AMB_DUCK_AREA);
  int b0 = (int)floorf((cz - (float)AMB_REACH) / (float)AMB_DUCK_AREA);
  int b1 = (int)floorf((cz + (float)AMB_REACH) / (float)AMB_DUCK_AREA);
  for (ay = b0; ay <= b1; ay++) {
    for (ax = a0; ax <= a1; ax++) {
      FxNearest spot;
      int gone;
      if (!fxDuckSpot(es, om, ax, ay, &spot)) continue;
      gone = fxDuckGone(es, ax, ay, spot.began);
      /* Scared off before this turn: nothing to draw. */
      if (gone >= 0 && (es->duckGone[gone].at < spot.began ||
                        es->clock - es->duckGone[gone].at >= AMB_DUCK_FLY)) {
        continue;
      }
      spot.d = (spot.x - cx) * (spot.x - cx) + (spot.z - cz) * (spot.z - cz);
      have = fxKeepNearest(best, have, AMB_DUCK_GROUPS, &spot);
    }
  }
  for (i = 0; i < have; i++) {
    FxNearest *s = &best[i];
    float y = fxHeightAt(es, heights, s->x, s->z) +
              fxWaterLevelAt(es, om, s->x, s->z);
    float age = es->clock - s->began;
    int gone, ducks = 2 + (int)((s->seed >> 4) % 3u);
    float wx, wz, t;
    bool landing = false, flying = true;
    if (fxDucksDown(es, s)) {
      /* A listed tank close by sends them off. */
      int j;
      for (j = 0; j < MAX_TANKS; j++) {
        const FxTank *tk = &es->tank[j];
        float dx = s->x - tk->x, dz = s->z - tk->z;
        if (tk->seen && dx * dx + dz * dz < AMB_DUCK_SHY * AMB_DUCK_SHY) {
          fxDuckScare(es, s->ax, s->ay, tk->x, tk->z);
          break;
        }
      }
    }
    gone = fxDuckGone(es, s->ax, s->ay, s->began);
    if (gone >= 0) {
      float dx = s->x - es->duckGone[gone].fromX;
      float dz = s->z - es->duckGone[gone].fromZ;
      float d = sqrtf(dx * dx + dz * dz);
      if (d < 0.05f) {
        dx = sinf(fxHashUnit(s->seed, 2) * TWO_PI_F);
        dz = cosf(fxHashUnit(s->seed, 2) * TWO_PI_F);
        d = 1.0f;
      }
      wx = dx / d;
      wz = dz / d;
      t = es->clock - es->duckGone[gone].at;
    } else {
      float a = fxHashUnit(s->seed, 12) * TWO_PI_F;
      wx = sinf(a);
      wz = -cosf(a);
      if (age < AMB_DUCK_LAND) {
        landing = true;
        t = AMB_DUCK_LAND - age;
      } else if (age > AMB_DUCK_TURN - AMB_DUCK_FLY) {
        t = age - (AMB_DUCK_TURN - AMB_DUCK_FLY);
      } else {
        flying = false;
        t = 0.0f;
      }
    }
    for (k = 0; k < ducks; k++) {
      uint32_t hk = fxHash(s->seed, (uint32_t)k, 31u);
      float ox = (fxHashUnit(hk, 0) - 0.5f) * 0.5f;
      float oz = (fxHashUnit(hk, 8) - 0.5f) * 0.5f;
      Scene3dPlacement *p;
      if (flying) {
        /* One after another: they come down together, the last from
           further off, and go up one by one. */
        float at = landing ? t * (1.0f + 0.12f * (float)k)
                           : t - 0.12f * (float)k;
        fxDuckFlying(om, s->x + ox, y, s->z + oz, wx, wz, at, landing, hk,
                     out, maxOut, count, spare);
        continue;
      }
      if (!fxInSight(om, (int)floorf(s->x + ox), (int)floorf(s->z + oz))) {
        continue;
      }
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_BIRD,
                  SCENE3D_BIRD_SITTING, kScene3dColourPlain);
      p->pos[0] = s->x + ox + 0.03f * sinf(es->clock * 0.13f + (float)k);
      p->pos[1] = y + 0.004f * sinf(es->clock * 1.1f + (float)k * 1.7f);
      p->pos[2] = s->z + oz + 0.03f * cosf(es->clock * 0.11f + (float)k);
      p->heading = fxHashUnit(hk, 16) * TWO_PI_F +
                   0.5f * sinf(es->clock * 0.07f + fxHashUnit(hk, 24) * 6.0f);
    }
  }
}

/* All of the life about the water, with ambient life on. */
static void fxDrawAmbient(Scene3dEntityState *es, const OverviewMap *om,
                          const uint8_t *heights, Scene3dPlacement *out,
                          int maxOut, int *count, Scene3dPlacement *spare) {
  float cx, cz;
  if (om == NULL || !fxAmbientOn(es) || !fxAmbientCentre(es, &cx, &cz)) {
    return;
  }
  fxDrawBubbles(es, om, heights, cx, cz, out, maxOut, count, spare);
  if (es->birdsOff) return;
  if (!es->gullsHidden) {
    fxDrawGulls(es, om, heights, cx, cz, out, maxOut, count, spare);
  }
  if (!es->ducksHidden) {
    fxDrawDucks(es, om, heights, cx, cz, out, maxOut, count, spare);
  }
}

/* ---- splashes ---- */

/* Whether the splashes of a boat taken or left and of a tank going down in
 * deep water are made: with more than the fewest effects (medium quality and
 * up), where a wading tank's wake and rings are, unless the skin turns them
 * off (BoatSplash=Off). The one place that decides. */
static bool fxSplashesOn(const Scene3dEntityState *es) {
  return !fxFewEffects(es) && (es->aliveOff & SCENE3D_ALIVE_SPLASHES) == 0;
}

/* Whether a tank last listed as `t` was, that is listed no more, was
 * standing in deep sea with no boat under it. */
static bool fxInDeepWater(const FxTank *t, const OverviewMap *om) {
  return (t->flags & SCENE3D_ENT_ON_BOAT) == 0 &&
         kindAt(om, t->x, t->z) == SCENE3D_GROUND_DEEP_SEA;
}

/* Square (mx, my), in sight, was seen to turn from river into a moored boat
 * (moored) or from a moored boat into river. */
static void fxNoteBoatSquare(Scene3dEntityState *es, int mx, int my,
                             bool moored) {
  int i, slot = 0;
  for (i = 0; i < FX_BOAT_SQUARES; i++) {
    if (es->boatSquare[i].at < es->boatSquare[slot].at) slot = i;
  }
  es->boatSquare[slot].x = (uint8_t)mx;
  es->boatSquare[slot].y = (uint8_t)my;
  es->boatSquare[slot].moored = moored;
  es->boatSquare[slot].at = es->clock;
}

/* Spray thrown up low round (x, z) on the water at height y: `count` puffs
 * `reach` out, going outwards. */
static void fxSprayRound(Scene3dEntityState *es, float x, float y, float z,
                         int count, float reach, float size) {
  int k;
  for (k = 0; k < count; k++) {
    float turn = (float)k * (TWO_PI_F / (float)count) + fxRandom(es) * 0.5f;
    FxPuff *f = fxAddPuff(es, x + sinf(turn) * reach, y + 0.05f,
                          z - cosf(turn) * reach, 0.60f, 0.25f, 0.60f,
                          es->colours.kWake);
    f->scale = size;
    f->drift[0] += sinf(turn) * 0.40f;
    f->drift[2] -= cosf(turn) * 0.40f;
  }
}

/* Pairs each tank whose boat flag has just changed with the square seen to
 * change with it, and makes the splash of a boat taken or left. Whichever
 * of the two is seen first waits FX_BOAT_WAIT for the other. */
static void fxBoatSplashes(Scene3dEntityState *es, const OverviewMap *om,
                           const uint8_t *heights) {
  int i, k;
  for (i = 0; i < MAX_TANKS; i++) {
    FxTank *t = &es->tank[i];
    if (t->boatAt <= 0.0f) continue;
    if (!fxSplashesOn(es) || es->clock - t->boatAt > FX_BOAT_WAIT) {
      t->boatAt = 0.0f;
      continue;
    }
    for (k = 0; k < FX_BOAT_SQUARES; k++) {
      float cx = (float)es->boatSquare[k].x + 0.5f;
      float cz = (float)es->boatSquare[k].y + 0.5f;
      float dx = cx - t->boatX, dz = cz - t->boatZ, y;
      if (es->boatSquare[k].at <= 0.0f ||
          es->clock - es->boatSquare[k].at > FX_BOAT_WAIT ||
          es->boatSquare[k].moored == t->boatOn ||
          dx * dx + dz * dz > FX_BOAT_REACH * FX_BOAT_REACH) {
        continue;
      }
      if (t->boatOn) {
        /* Taken: the hull pushes off, where the tank is. */
        y = fxHeightAt(es, heights, t->boatX, t->boatZ) +
            fxWaterLevelAt(es, om, t->boatX, t->boatZ);
        fxWaterBurst(es, t->boatX, y, t->boatZ, 1.10f, 0.0f);
        fxSprayRound(es, t->boatX, y, t->boatZ, 8, 0.36f, 0.80f);
        es->boatsTaken++;
      } else {
        /* Left: the boat rocks where it lies. */
        y = fxHeightAt(es, heights, cx, cz) + fxWaterLevelAt(es, om, cx, cz);
        fxWaterBurst(es, cx, y, cz, 0.90f, 0.10f);
        fxSprayRound(es, cx, y, cz, 5, 0.36f, 0.60f);
        es->boatsLeft++;
      }
      es->boatSquare[k].at = 0.0f;
      t->boatAt = 0.0f;
      break;
    }
  }
}

void scene3dEntitiesBoatSplashesIn(const Scene3dEntityState *state,
                                   uint32_t *taken, uint32_t *left) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  if (taken != NULL) *taken = es->boatsTaken;
  if (left != NULL) *left = es->boatsLeft;
}

/* A tank has been lost: what is left of it burns where it stood, or sinks on
 * the water. */
static void fxWreck(Scene3dEntityState *es, FxTank *t, const OverviewMap *om) {
  FxSpot *w;
  /* Gone down in deep water with no boat: it sinks, and nothing blows up. */
  bool sunk = fxSplashesOn(es) && fxInDeepWater(t, om);
  t->goneAt = 0.0f;
  if (t->flags & SCENE3D_ENT_SELF) {
    es->selfWreckAt = es->clock;
    es->selfWreckPos[0] = t->x;
    es->selfWreckPos[1] = t->y;
    es->selfWreckPos[2] = t->z;
    /* Its wreck is made on the water (param below) at every quality, so
       this does not ask whether the splashes are on. */
    es->selfSank = fxInDeepWater(t, om);
  }
  w = fxSpot(es, es->wreck, FX_WRECKS, t->x, t->y, t->z);
  w->heading = t->heading;
  es->wreckBroken[w - es->wreck] = false;
  if (fxFull(es) && !sunk) {
    /* It goes up in a blast of its own, bigger than a shell's. */
    FxBlast *b = &es->blast[0];
    int k;
    for (k = 0; k < FX_BLASTS; k++) {
      if (!es->blast[k].used) {
        b = &es->blast[k];
        break;
      }
      if (es->blast[k].born < b->born) b = &es->blast[k];
    }
    memset(b, 0, sizeof(*b));
    b->used = true;
    b->water = (t->flags & SCENE3D_ENT_ON_BOAT) ||
               isWaterKind(kindAt(om, t->x, t->z));
    b->pos[0] = t->x;
    b->pos[1] = t->y;
    b->pos[2] = t->z;
    b->born = es->clock;
    b->seed = fxHash((uint32_t)(t->x * 256.0f), (uint32_t)(t->z * 256.0f),
                     (uint32_t)(es->clock * 100.0f));
    /* And burns on, towering over where it was. */
    if (!b->water && !es->skinBursts) {
      fxStartBurn(es, t->x, t->y, t->z, true, true, 0.0f,
                  es->colours.kBurnSmoke);
    }
  }
  /* On the water there is nothing for it to lie on: the hull goes down by
     the stern in a burst of spray and leaves a ring. */
  if ((t->flags & SCENE3D_ENT_ON_BOAT) || isWaterKind(kindAt(om, t->x, t->z))) {
    int k;
    if (fxWaterRingsShown(es)) {
      fxWaterBurst(es, t->x, t->y, t->z, FX_RING_SINK, 0.2f);
    } else {
      FxSpot *r = fxSpot(es, es->ripple, FX_RIPPLES, t->x, t->y, t->z);
      r->born = es->clock + 0.2f;
      r->scale = FX_RING_SINK;
    }
    /* 2: it was on a boat, and the boat goes down under it. */
    w->param = (uint8_t)((t->flags & SCENE3D_ENT_ON_BOAT) ? 2 : 1);
    /* A wreck on the water keeps the seconds to its next spray in its scale,
       which a new spot has at 1: the spray starts with the sinking. */
    w->scale = 0.0f;
    for (k = 0; k < 8; k++) {
      float turn = (float)k * (TWO_PI_F / 8.0f) + fxRandom(es) * 0.5f;
      FxPuff *s = fxAddPuff(es, t->x + sinf(turn) * 0.26f, t->y + 0.05f,
                            t->z - cosf(turn) * 0.26f, 0.95f, 0.30f, 0.80f,
                            es->colours.kWake);
      s->scale = 0.70f;
      s->drift[0] += sinf(turn) * 0.45f;
      s->drift[2] -= cosf(turn) * 0.45f;
    }
    /* And as the last of it goes under the water closes over it. */
    if (sunk) {
      fxWaterBurst(es, t->x, t->y, t->z, 0.90f, FX_SINK_LIFE * FX_SINK_CLOSE);
    }
  }
}

/* The air coming up from hull `w` going down on the water, `age` seconds
 * after it was lost, with the splashes on (see FX_SINK_BUBBLES). Where each
 * bubble comes up, when, and how big it is come from the wreck's place and
 * heading, so the same moment is always drawn the same way. They sit on the
 * water's surface there, as a wading tank's rings do. */
static void fxDrawSinkBubbles(Scene3dEntityState *es, const OverviewMap *om,
                              const FxSpot *w, float age,
                              const uint8_t *heights,
                              Scene3dPlacement *out, int maxOut, int *count,
                              Scene3dPlacement *spare) {
  const float span = FX_SINK_LIFE + FX_SINK_BUBBLE_LATE;
  float fx = sinf(w->heading), fz = -cosf(w->heading), y;
  uint32_t seed;
  int k;
  if (!fxSplashesOn(es)) return;
  y = fxHeightAt(es, heights, w->pos[0], w->pos[2]) +
      fxWaterLevelAt(es, om, w->pos[0], w->pos[2]);
  seed = fxHash((uint32_t)(int32_t)(w->pos[0] * 256.0f),
                (uint32_t)(int32_t)(w->pos[2] * 256.0f),
                (uint32_t)(int32_t)(w->heading * 1024.0f) + 7919u);
  for (k = 0; k < FX_SINK_BUBBLES; k++) {
    uint32_t h = fxHash(seed, (uint32_t)k, 7927u);
    /* Spread evenly over the bubbles, then squared: many come up at first
       and fewer later on. */
    float u = ((float)k + fxHashUnit(h, 0)) / (float)FX_SINK_BUBBLES;
    float at = span * u * u, b = age - at;
    float along = (fxHashUnit(h, 8) - 0.5f) * SCENE3D_TANK_LENGTH * 0.85f;
    float aside = (fxHashUnit(h, 16) - 0.5f) * SCENE3D_TANK_WIDTH * 0.85f;
    float size = (0.7f + 0.3f * fxHashUnit(h, 24)) * (1.0f - 0.35f * at / span);
    Scene3dPlacement *p;
    if (b < 0.0f || b >= FX_SINK_BUBBLE_SWELL + FX_SINK_BUBBLE_RING) continue;
    if (b < FX_SINK_BUBBLE_SWELL) {
      float part = b / FX_SINK_BUBBLE_SWELL;
      int stage = (int)(part * (float)SCENE3D_BUBBLE_STAGES);
      if (stage > SCENE3D_BUBBLE_STAGES - 1) stage = SCENE3D_BUBBLE_STAGES - 1;
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_RIPPLE,
                  SCENE3D_RIPPLE_BUBBLE + stage, kScene3dColourPlain);
      p->pos[1] = y + 0.002f;
      p->scale = FX_SINK_BUBBLE_SIZE * size * (0.55f + 0.45f * part);
    } else {
      float part = (b - FX_SINK_BUBBLE_SWELL) / FX_SINK_BUBBLE_RING;
      float spread = 1.0f - (1.0f - part) * (1.0f - part);
      int stage = (int)(part * (float)SCENE3D_RIPPLE_STAGES);
      if (stage > SCENE3D_RIPPLE_STAGES - 1) stage = SCENE3D_RIPPLE_STAGES - 1;
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_RIPPLE,
                  SCENE3D_RIPPLE_GENTLE + stage, kScene3dColourPlain);
      p->pos[1] = y + 0.006f;
      p->heading = fxHashUnit(h, 4) * TWO_PI_F;
      p->scale = FX_SINK_BUBBLE_RINGS * size * (0.3f + 0.7f * spread);
    }
    /* Forward along the hull and out to its right. */
    p->pos[0] = w->pos[0] + fx * along - fz * aside;
    p->pos[2] = w->pos[2] + fz * along + fx * aside;
  }
}

/* An explosion on land at (x, z) with water within FX_SHORE_REACH of it, at
 * high and ultra quality: the blast shakes the water beside it, and a set
 * of rings, a little smaller than a splash's, goes out from the first point
 * of water found that far from it, looking round from the north. They are
 * laid at the water's level, so the bank, which stands over that level,
 * hides the part of each ring that would lie on land. */
static void fxShoreRings(Scene3dEntityState *es, const OverviewMap *om,
                         const uint8_t *heights, float x, float z) {
  int k;
  if (!fxWaterRingsShown(es)) return;
  for (k = 0; k < 8; k++) {
    float turn = (float)k * (TWO_PI_F / 8.0f);
    float wx = x + sinf(turn) * FX_SHORE_REACH;
    float wz = z - cosf(turn) * FX_SHORE_REACH;
    if (isWaterKind(kindAt(om, wx, wz))) {
      float y = fxHeightAt(es, heights, wx, wz) +
                fxWaterLevelAt(es, om, wx, wz);
      fxWaterBurst(es, wx, y, wz, FX_SHORE_RINGS, 0.10f);
      return;
    }
  }
}

/* An explosion in the lists. The first time one is seen it scorches the
 * ground, shakes the camera and may be a tank blowing up; once it is dying
 * it leaves smoke hanging. Returns true the first time. */
static bool fxBang(Scene3dEntityState *es, float x, float y, float z,
                   int stage, bool onWater, const OverviewMap *om,
                   const uint8_t *heights, float *seenAt) {
  /* At ultra the blast burns on as the entity builder's own (FxBurn); a
     skin's explosion keeps the smoke it has at high. */
  bool fullSmoke = fxFull(es) && !es->skinBursts;
  int i, slot = 0, found = -1;
  for (i = 0; i < FX_BANGS; i++) {
    float dx = es->bang[i].x - x, dz = es->bang[i].z - z;
    if (es->bang[i].seenAt > 0.0f && es->clock - es->bang[i].seenAt < 1.0f &&
        dx * dx + dz * dz < 0.04f) {
      found = i;
      break;
    }
    if (es->bang[i].seenAt < es->bang[slot].seenAt) slot = i;
  }
  if (found < 0) {
    es->bang[slot].x = x;
    es->bang[slot].z = z;
    es->bang[slot].seenAt = es->clock;
    es->bang[slot].smoked = false;
    /* One that is part burnt already came into the lists late, and one seen
       after a gap may have: neither is known to have gone off just now. */
    es->bang[slot].fresh = stage <= FX_BANG_NEW && !es->gap && es->started;
  }
  i = found >= 0 ? found : slot;
  *seenAt = es->bang[i].seenAt;
  if (!fullSmoke && !es->bang[i].smoked && stage >= 5 && !onWater) {
    es->bang[i].smoked = true;
    /* Two small pale wisps that climb away and thin out. */
    FxPuff *wisp = fxAddPuff(es, x, y + 0.10f, z, 0.75f, 0.16f, FX_HANG_LIFE,
                             es->colours.kHangSmoke);
    wisp->scale = 0.62f;
    wisp = fxAddPuff(es, x + 0.08f, y + 0.22f, z - 0.05f, 0.90f, 0.16f,
                     FX_HANG_LIFE, es->colours.kHangSmoke);
    wisp->scale = 0.50f;
  }
  if (found >= 0) return false;

  /* Marks are left only by an explosion that is in the lists, here and
     now: this is the one place a scorch or a ring is made. */
  if (onWater) {
    /* Once the splash is up; the open sea's are bigger. */
    fxWaterBurst(es, x, y, z,
                 kindAt(om, x, z) == SCENE3D_GROUND_DEEP_SEA ? FX_BURST_SEA
                                                             : 1.0f,
                 0.15f);
  } else {
    fxScorchMark(es, heights, om, x, z);
    fxShoreRings(es, om, heights, x, z);
  }
  if (!es->bang[slot].fresh) return true;
  /* Birds in trees on or beside it fly up, and ducks on the water near it
     fly off. */
  if (!onWater) fxScatterAt(es, om, heights, x, z);
  fxDucksStartle(es, om, x, z);
  /* The aerial of a tank in this build that it went off on, or beside, is
     thrown away from it; one right on top of the tank throws it back. */
  for (i = 0; i < MAX_TANKS && fxMotion(es); i++) {
    FxTank *t = &es->tank[i];
    float ax, az, dx, dz, d;
    fxAerialFoot(fxPoints(es), t->heading, &ax, &az);
    dx = t->x + ax - x;
    dz = t->z + az - z;
    d = sqrtf(dx * dx + dz * dz);
    if (!t->seen || d > SCENE3D_AERIAL_JOLT_NEAR) continue;
    if (d < 0.05f) {
      dx = -sinf(t->heading);
      dz = cosf(t->heading);
      d = 1.0f;
    }
    dx /= d;
    dz /= d;
    fxAerialKick(t,
                 FX_AERIAL_JOLT * (dx * sinf(t->heading) - dz * cosf(t->heading)),
                 FX_AERIAL_JOLT * (dx * cosf(t->heading) + dz * sinf(t->heading)));
  }
  /* A tank that left the lists a moment ago with this on top of it, from
     where it could not have gone out of sight and where the player can
     still see, blew up. The player's own tank does not hide from the
     player, so for it the explosion is enough. */
  for (i = 0; i < MAX_TANKS; i++) {
    FxTank *t = &es->tank[i];
    float dx = t->x - x, dz = t->z - z;
    if (t->goneAt > 0.0f && es->clock - t->goneAt <= FX_WRECK_WAIT &&
        fabsf(dx) <= FX_WRECK_NEAR && fabsf(dz) <= FX_WRECK_NEAR &&
        ((t->flags & SCENE3D_ENT_SELF) != 0 ||
         (t->inSight && fxCannotHide(om, t->x, t->z)))) {
      fxWreck(es, t, om);
    }
  }
  /* The camera shakes with how close it was to the player's tank. */
  if (es->selfSeen && fxDetail(es)->shake != 0) {
    float dx = es->selfPos[0] - x, dz = es->selfPos[2] - z;
    float d = sqrtf(dx * dx + dz * dz);
    float amount = d < 0.9f ? 1.0f : 0.6f * fxClamp01(1.0f - d / FX_SHAKE_REACH);
    amount *= amount > 0.99f ? 1.0f : fxClamp01(1.0f - d / FX_SHAKE_REACH);
    if (amount > es->shake) es->shake = amount;
  }
  return true;
}

float scene3dEntitiesTakeShakeIn(Scene3dEntityState *state) {
  Scene3dEntityState *es = fxOf(state);
  float shake = es->shake;
  es->shake = 0.0f;
  return shake;
}

bool scene3dEntitiesSelfWreckIn(const Scene3dEntityState *state, float pos[3],
                                float *age) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  float since = es->clock - es->selfWreckAt;
  if (es->selfWreckAt <= 0.0f || since > FX_HOLD_TIME || es->selfSeen) {
    return false;
  }
  if (pos != NULL) memcpy(pos, es->selfWreckPos, sizeof(es->selfWreckPos));
  if (age != NULL) *age = since;
  return true;
}

bool scene3dEntitiesSelfSankIn(const Scene3dEntityState *state) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  return es->selfSank;
}

/* ---- a wreck broken in two ---- */

void scene3dEntityTopHalfStart(Scene3dEntityTopHalf *h, const float wreck[3],
                               float heading, float rest, uint32_t seed) {
  /* Thrown hard: a turn or more a second each way, the way of each from
     the seed, so no two go the same. */
  float a = fxHashUnit(seed, 0), b = fxHashUnit(seed, 8),
        c = fxHashUnit(seed, 16), side = fxHashUnit(seed, 24) * TWO_PI_F;
  memset(h, 0, sizeof(*h));
  h->pos[0] = wreck[0];
  h->pos[1] = wreck[1] + SCENE3D_WRECK_TOP_LIFT;
  h->pos[2] = wreck[2];
  h->heading = heading;
  h->spin[0] = (a < 0.5f ? -1.0f : 1.0f) * (5.0f + 6.0f * a);
  h->spin[1] = (b < 0.5f ? -1.0f : 1.0f) * (6.0f + 8.0f * b);
  h->spin[2] = (c < 0.5f ? -1.0f : 1.0f) * (3.0f + 5.0f * c);
  h->scale = SCENE3D_TOP_SCALE;
  h->lead[0] = sinf(side);
  h->lead[1] = -cosf(side);
  h->rest = rest > 0.0f ? rest : SCENE3D_WRECK_TOP_REST;
  /* Most come down on their foot; some on their roof. */
  h->restRoll = fxHash(seed, 7u, 31u) % 3u == 0u ? 0.5f * TWO_PI_F : 0.0f;
}

static float fxTurnOn(float angle, float rate, float dt) {
  return remainderf(angle + rate * dt, TWO_PI_F);
}

/* The top half's own arc while its fireball flies, `age` seconds after it
 * was thrown: up fast to the peak and out ahead of the fireball in
 * SCENE3D_TOP_UP, then sinking only a little while the fireball flies on,
 * so it is still up over the fireball's smoke. It comes down once the
 * fireball has gone (scene3dEntityTopHalfLand). Gives its height over the
 * ground and how far ahead of the fireball it is. */
static float fxTopHeight(float age, float *lead) {
  float over = SCENE3D_TOP_PEAK - SCENE3D_WRECK_TOP_LIFT, u, h, late;
  if (age < 0.0f) age = 0.0f;
  u = age < SCENE3D_TOP_UP ? age / SCENE3D_TOP_UP : 1.0f;
  u = 1.0f - (1.0f - u) * (1.0f - u);
  h = over * u;
  if (age > SCENE3D_TOP_UP) {
    late = (age - SCENE3D_TOP_UP) / FX_TOP_SAG_TIME;
    h -= over * FX_TOP_SAG * (late < 1.0f ? late * late : 2.0f * late - 1.0f);
    if (h < 0.0f) h = 0.0f;
  }
  if (lead != NULL) *lead = SCENE3D_TOP_LEAD * u;
  return SCENE3D_WRECK_TOP_LIFT + h;
}

/* And how fast it is going up then, squares a second. */
static float fxTopRise(float age) {
  const float step = 1.0f / 256.0f;
  return (fxTopHeight(age + step, NULL) - fxTopHeight(age, NULL)) / step;
}

/* An angle turned `share` of the short way round to `to`. */
static float fxTurnTowards(float angle, float to, float share) {
  return remainderf(angle + remainderf(to - angle, TWO_PI_F) * share,
                    TWO_PI_F);
}

bool scene3dEntityTopHalfStep(Scene3dEntityTopHalf *h, float x, float z,
                              float vx, float vz, float ground,
                              float leanPitch, float leanRoll, float age,
                              float dt) {
  float follow, lead, speed, settle = 0.0f;
  if (h->scale <= 0.0f) return false;
  if (!(dt > 0.0f)) return true;
  if (age < 0.0f) age = 0.0f;
  if (h->landing) {
    /* Down from where it was, going up as fast as it was, to where its
       fireball went off: the curve that meets both. */
    float d = h->landTime, t = age - h->landAt, u, k, end, w;
    end = h->sea ? FX_TOP_UNDER : h->rest;
    if (t >= d) {
      if (h->sea) {
        /* Gone under the sea. */
        h->scale = 0.0f;
        return false;
      }
      /* Lying where it came down, on its foot or its roof and leaning as
         the ground does, after a little bounce as it lands. */
      t -= d;
      h->down = true;
      h->scale = 1.0f;
      h->pos[0] = h->landTo[0];
      h->pos[2] = h->landTo[1];
      h->pos[1] = ground + h->rest;
      if (t < FX_TOP_THUMP_TIME) {
        h->pos[1] += FX_TOP_THUMP * sinf((0.5f * TWO_PI_F) * t /
                                         FX_TOP_THUMP_TIME);
      }
      h->pitch = leanPitch;
      h->roll = remainderf(h->restRoll + leanRoll, TWO_PI_F);
      return true;
    }
    if (t < 0.0f) t = 0.0f;
    u = t / d;
    k = (end - h->landFrom[1] - h->landRise * d) / (d * d);
    w = u * u * (3.0f - 2.0f * u);
    h->pos[0] = h->landFrom[0] + (h->landTo[0] - h->landFrom[0]) * w +
                h->lead[0] * h->landBow * sinf((0.5f * TWO_PI_F) * u);
    h->pos[2] = h->landFrom[2] + (h->landTo[1] - h->landFrom[2]) * w +
                h->lead[1] * h->landBow * sinf((0.5f * TWO_PI_F) * u);
    h->pos[1] = ground + h->landFrom[1] + h->landRise * t + k * t * t;
    if (!h->sea) {
      /* Back to its own size as it comes down, and turning less and less
         over the last of the way until it lies as it will land. */
      h->scale = SCENE3D_TOP_SCALE + (1.0f - SCENE3D_TOP_SCALE) * w;
      settle = fxClamp01((u - FX_TOP_SETTLE) / (1.0f - FX_TOP_SETTLE));
    }
  } else {
    /* Ahead of the fireball the way it goes, or out to the side while it
       hardly moves, and up over it. */
    speed = sqrtf(vx * vx + vz * vz);
    if (speed > 0.5f) {
      h->lead[0] = vx / speed;
      h->lead[1] = vz / speed;
    }
    h->pos[1] = ground + fxTopHeight(age, &lead);
    /* Closing on a place that moves leaves it behind by the speed over the
       rate: aimed that much further on, it keeps its lead. */
    follow = 1.0f - expf(-FX_TOP_RATE * dt);
    x += h->lead[0] * lead + vx / FX_TOP_RATE;
    z += h->lead[1] * lead + vz / FX_TOP_RATE;
    h->pos[0] += (x - h->pos[0]) * follow;
    h->pos[2] += (z - h->pos[2]) * follow;
  }
  h->heading = fxTurnOn(h->heading, h->spin[0] * (1.0f - settle), dt);
  h->pitch = fxTurnOn(h->pitch, h->spin[1] * (1.0f - settle), dt);
  h->roll = fxTurnOn(h->roll, h->spin[2] * (1.0f - settle), dt);
  if (settle > 0.0f) {
    h->pitch = fxTurnTowards(h->pitch, leanPitch, settle);
    h->roll = fxTurnTowards(h->roll, h->restRoll + leanRoll, settle);
  }
  return true;
}

float scene3dEntityTopHalfLand(Scene3dEntityTopHalf *h, float x, float z,
                               float ground, float age, bool sea) {
  float rise, height, d, end;
  if (h->landing) return h->landTime - (age - h->landAt);
  height = fxTopHeight(age, NULL);
  rise = fxTopRise(age);
  if (h->pos[1] - ground > height) height = h->pos[1] - ground;
  if (height < 0.0f) height = 0.0f;
  d = FX_TOP_LAND + FX_TOP_LAND_FALL * height;
  if (d < FX_TOP_LEAST - age) d = FX_TOP_LEAST - age;
  h->landing = true;
  h->sea = sea;
  h->landAt = age;
  h->landTime = d;
  h->landFrom[0] = h->pos[0];
  h->landFrom[1] = height;
  h->landFrom[2] = h->pos[2];
  h->landTo[0] = x;
  h->landTo[1] = z;
  /* Already coming down: no faster than would take it straight to where
     it ends, so it does not go under there and back up. */
  end = sea ? FX_TOP_UNDER : h->rest;
  {
    float most = (end - height) / d;
    h->landRise = rise < most ? most : rise;
  }
  /* One whose fireball went off soon after it was thrown has not gone far
     out yet: it goes out to the side as it comes down. */
  h->landBow = FX_TOP_BOW * (1.0f - fxClamp01(age / SCENE3D_TOP_UP));
  return d;
}

int scene3dEntitiesTopHalvesIn(const Scene3dEntityState *state,
                               Scene3dEntityTopHalf *out, int max) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int i, n = 0;
  for (i = 0; i < FX_TOPS; i++) {
    if (!es->top[i].used || es->top[i].half.scale <= 0.0f) continue;
    if (out != NULL && n < max) out[n] = es->top[i].half;
    n++;
  }
  return n;
}

bool scene3dEntitiesTopHalfFrameIn(const Scene3dEntityState *state,
                                   const float fire[3], float out[3]) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  const Scene3dEntityTopHalf *best = NULL;
  float bestD = SCENE3D_TOP_FRAME_NEAR * SCENE3D_TOP_FRAME_NEAR;
  int i, c;
  for (i = 0; i < FX_TOPS; i++) {
    const Scene3dEntityTopHalf *h = &es->top[i].half;
    float dx = h->pos[0] - fire[0], dz = h->pos[2] - fire[2];
    float d = dx * dx + dz * dz;
    if (!es->top[i].used || h->scale <= 0.0f || d > bestD) continue;
    bestD = d;
    best = h;
  }
  for (c = 0; c < 3; c++) {
    out[c] = fire[c];
    if (best != NULL) out[c] += (best->pos[c] - fire[c]) * SCENE3D_TOP_FRAME;
  }
  return best != NULL;
}

/* The ground, or the water, under (x, z). */
static float fxTopGround(const Scene3dEntityState *es, const OverviewMap *om,
                         const uint8_t *heights, float x, float z) {
  float y = fxHeightAt(es, heights, x, z);
  Scene3dGroundKind kind = kindAt(om, x, z);
  return isWaterKind(kind) ? y + fxWaterLevelOf(es, kind) : y;
}

/* What a top half comes down on at (x, z), facing `heading`, and how that
 * leans: the deep sea's surface, which it goes under; a river's bed under
 * the water, a moored boat's square too (a boat is no place to lie on); the
 * top of a building's wall; and anywhere else the ground, leaning as a
 * tank there would, in a crater's bowl too. Nothing in its way stops it:
 * a tank, a tree or the stumps of a broken wall do not, and a fireball does
 * not end on a pillbox. */
static float fxTopRestOn(const Scene3dEntityState *es, const OverviewMap *om,
                         const uint8_t *heights, float x, float z,
                         float heading, bool *sea, float *pitch,
                         float *roll) {
  Scene3dGroundKind kind = kindAt(om, x, z);
  float y = fxHeightAt(es, heights, x, z);
  *sea = kind == SCENE3D_GROUND_DEEP_SEA;
  *pitch = *roll = 0.0f;
  if (*sea) return y + fxWaterLevelOf(es, kind);
  if (kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_BOAT) {
    return y + SCENE3D_RIVER_LEVEL -
           (es->riverBed > 0.0f ? es->riverBed : SCENE3D_RIVER_DEPTH);
  }
  if (kind == SCENE3D_GROUND_BUILDING) return y + SCENE3D_WALL_HEIGHT;
  return tankOnGround(es, heights, x, z, heading,
                      fxShapeLeans(om, x, z, heading), pitch, roll);
}

/* How long the hull of wreck slot w is drawn, seconds after it was made:
 * on land, and lost on the water. */
static float fxHullLife(const FxSpot *w) {
  return w->param != 0 ? FX_SINK_LIFE : FX_WRECK_LIFE;
}

/* How far the top half of wreck slot w has sunk into the ground: as its
 * hull sinks over its last second, so that it is under as the hull goes;
 * or -1 once its hull is gone, or the slot made again for another tank. */
static float fxTopSunk(const Scene3dEntityState *es, const FxTop *t) {
  const FxSpot *w = &es->wreck[t->wreck];
  float age, life;
  if (!w->used || w->born != t->wreckBorn) return -1.0f;
  age = es->clock - w->born;
  life = fxHullLife(w);
  if (age >= life) return -1.0f;
  return age > life - 1.0f
             ? FX_TOP_SINK * t->half.rest * (age - (life - 1.0f))
             : 0.0f;
}

/* Each top half in the air finds its fireball among this build's, nearest
 * where it last saw it; a fireball no top half took that is by a wreck made
 * a moment ago starts that wreck's; and then every one is moved on. One
 * whose fireball has gone goes too, into the last explosion or the water. */
static void fxTopsFollow(Scene3dEntityState *es, const float (*fires)[2],
                         int fireCount, const OverviewMap *om,
                         const uint8_t *heights, float dt) {
  bool taken[FX_TOP_FIRES];
  int i, k;
  memset(taken, 0, sizeof(taken));
  for (i = 0; i < FX_TOPS; i++) {
    FxTop *t = &es->top[i];
    int best = -1;
    float bestD = FX_TOP_FOLLOW * FX_TOP_FOLLOW;
    if (!t->used || t->half.landing) continue;
    for (k = 0; k < fireCount; k++) {
      float dx = fires[k][0] - t->fire[0], dz = fires[k][1] - t->fire[1];
      float d = dx * dx + dz * dz;
      if (!taken[k] && d <= bestD) {
        bestD = d;
        best = k;
      }
    }
    if (best < 0) {
      /* Its fireball has gone off where it was last listed, and the top
         half comes down there, into a splash where that is water. One that
         went into the deep sea was gone as it got there, a step on from
         where it was last listed: the top half goes into the sea there. */
      bool sea;
      float lp, lr, on, down;
      float ahead[2] = { t->fire[0] + t->vel[0] * FX_TOP_STEP_TIME,
                         t->fire[1] + t->vel[1] * FX_TOP_STEP_TIME };
      Scene3dGroundKind kind;
      if (kindAt(om, ahead[0], ahead[1]) == SCENE3D_GROUND_DEEP_SEA) {
        t->fire[0] = ahead[0];
        t->fire[1] = ahead[1];
      }
      kind = kindAt(om, t->fire[0], t->fire[1]);
      on = fxTopRestOn(es, om, heights, t->fire[0], t->fire[1],
                       t->half.heading, &sea, &lp, &lr);
      down = scene3dEntityTopHalfLand(&t->half, t->fire[0], t->fire[1], on,
                                      es->clock - t->born, sea);
      t->vel[0] = t->vel[1] = 0.0f;
      if (isWaterKind(kind) || kind == SCENE3D_GROUND_BOAT) {
        fxWaterBurst(es, t->fire[0],
                     fxTopGround(es, om, heights, t->fire[0], t->fire[1]),
                     t->fire[1], 0.6f, 0.85f * down);
      }
      continue;
    }
    taken[best] = true;
    if (bestD > 1e-8f) {
      /* It has stepped on: the way it goes, from the last step. */
      float since = es->clock - t->fireAt;
      float vx = 0.0f, vz = 0.0f, speed;
      if (since > 1e-3f) {
        vx = (fires[best][0] - t->fire[0]) / since;
        vz = (fires[best][1] - t->fire[1]) / since;
      }
      speed = sqrtf(vx * vx + vz * vz);
      if (speed > FX_TOP_SPEED) {
        vx *= FX_TOP_SPEED / speed;
        vz *= FX_TOP_SPEED / speed;
      }
      t->vel[0] = vx;
      t->vel[1] = vz;
      t->fire[0] = fires[best][0];
      t->fire[1] = fires[best][1];
      t->fireAt = es->clock;
    }
  }
  /* New ones, off wrecks made a moment ago. */
  for (k = 0; k < fireCount; k++) {
    int w = -1;
    float bestD = FX_TOP_NEAR * FX_TOP_NEAR;
    FxTop *t = NULL;
    if (taken[k]) continue;
    for (i = 0; i < FX_WRECKS; i++) {
      const FxSpot *s = &es->wreck[i];
      float dx = s->pos[0] - fires[k][0], dz = s->pos[2] - fires[k][1];
      float d = dx * dx + dz * dz;
      if (!s->used || es->wreckBroken[i] ||
          es->clock - s->born > FX_TOP_START || d > bestD) {
        continue;
      }
      bestD = d;
      w = i;
    }
    if (w < 0) continue;
    for (i = 0; i < FX_TOPS; i++) {
      if (!es->top[i].used) {
        t = &es->top[i];
        break;
      }
      if (t == NULL || es->top[i].born < t->born) t = &es->top[i];
    }
    memset(t, 0, sizeof(*t));
    t->used = true;
    t->born = es->clock;
    t->fire[0] = fires[k][0];
    t->fire[1] = fires[k][1];
    t->fireAt = es->clock;
    t->wreck = w;
    t->wreckBorn = es->wreck[w].born;
    scene3dEntityTopHalfStart(
        &t->half, es->wreck[w].pos, es->wreck[w].heading,
        fxPoints(es)->topRest,
        fxHash((uint32_t)(int32_t)(fires[k][0] * 256.0f),
               (uint32_t)(int32_t)(fires[k][1] * 256.0f), 4099u));
    es->wreckBroken[w] = true;
    taken[k] = true;
  }
  for (i = 0; i < FX_TOPS; i++) {
    FxTop *t = &es->top[i];
    float ahead = es->clock - t->fireAt, x, z, ground, lp = 0.0f, lr = 0.0f;
    bool sea;
    if (!t->used) continue;
    /* It lies there as long as its hull does, and goes with it. */
    if (fxTopSunk(es, t) < 0.0f) {
      t->used = false;
      continue;
    }
    /* Carried on the way its fireball goes between the lists' steps, so it
       moves every frame. */
    if (ahead > FX_TOP_AHEAD) ahead = FX_TOP_AHEAD;
    x = t->fire[0] + t->vel[0] * ahead;
    z = t->fire[1] + t->vel[1] * ahead;
    if (t->half.landing) {
      /* What it comes down on, as it is now: a crater made there or water
         flooding in is lain in. */
      ground = fxTopRestOn(es, om, heights, t->half.landTo[0],
                           t->half.landTo[1], t->half.heading, &sea, &lp,
                           &lr);
    } else {
      ground = fxTopGround(es, om, heights, t->half.pos[0], t->half.pos[2]);
    }
    if (!scene3dEntityTopHalfStep(&t->half, x, z, t->vel[0], t->vel[1],
                                  ground, lp, lr, es->clock - t->born, dt)) {
      t->used = false;
      continue;
    }
    /* It lands with a puff of dust where that is ground. */
    if (t->half.down && !t->dusted) {
      t->dusted = true;
      if (dt > 0.0f && !fxFewEffects(es) &&
          !isWaterKind(kindAt(om, t->half.pos[0], t->half.pos[2])) &&
          kindAt(om, t->half.pos[0], t->half.pos[2]) !=
              SCENE3D_GROUND_BOAT) {
        int k2;
        for (k2 = 0; k2 < 3; k2++) {
          FxPuff *f = fxAddPuff(es, t->half.pos[0], ground + 0.03f,
                                t->half.pos[2], 0.20f, 0.22f, 0.7f,
                                es->colours.kDust);
          if (f != NULL) f->scale = 0.55f;
        }
      }
    }
  }
}

/* ---- the ground changing ---- */

/* Finds the live pillboxes that are damaged enough to smoke. */
static void fxFindPills(Scene3dEntityState *es, const OverviewMap *om) {
  int x, y;
  es->pillCount = 0;
  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      int armour = 15;
      if (!scene3dGroundPillOfTile(om->tile[x][y], &armour, NULL)) continue;
      if (armour > FX_SMOKE_ARMOUR) continue;
      if (scene3dGroundIsRemembered(om->flags[x][y])) continue;
      if (es->pillCount >= FX_PILLS) return;
      es->pill[es->pillCount].mx = (uint8_t)x;
      es->pill[es->pillCount].my = (uint8_t)y;
      es->pill[es->pillCount].armour = (uint8_t)armour;
      es->pillCount++;
    }
  }
}

/* A drift of leaves let go at (x, y, z) `delay` seconds from now. */
static void fxLeaves(Scene3dEntityState *es, float x, float y, float z,
                     float delay, bool autumn) {
  FxSpot *l = fxSpot(es, es->leaves, FX_LEAVES, x, y, z);
  l->born = es->clock + delay;
  l->heading = fxRandom(es) * TWO_PI_F;
  l->scale = 1.0f + 0.4f * fxRandom(es);
  l->param = (uint8_t)(fxRandom(es) * 255.0f);
  memcpy(l->rgba, autumn ? es->colours.kLeafAutumn : es->colours.kLeafGreen, 4);
}

/* The miniature look's own trees that stood on the square, each of its own
 * kind, size and shade (scene3dGroundFelledAt), fall, one after another,
 * each snapped off over a stump that stands until it has sunk away with the
 * tree: the ones whose variant the skin does not give (`given`, a bit for
 * each of the square's trees, gives it). Which way each falls and the leaves
 * shaken from it are left to fxAimFelled, once this build's explosions are
 * known. */
static void fxFellUltraTrees(Scene3dEntityState *es, const OverviewMap *om,
                             int mx, int my, const uint8_t *heights,
                             uint32_t given) {
  Scene3dGroundFelled tree[SCENE3D_TREES_PER_SQUARE];
  int count = scene3dGroundFelledAt(om, mx, my, tree), i;
  for (i = 0; i < count; i++) {
    if ((given >> i) & 1u) continue;
    float x = (float)mx + tree[i].fx, z = (float)my + tree[i].fz;
    FxSpot *f = fxSpot(es, es->felled, FX_FELLED, x,
                       fxHeightAt(es, heights, x, z), z);
    f->heading = tree[i].heading;
    f->scale = tree[i].scale;
    f->param = (uint8_t)(SCENE3D_TREE_FELLED + tree[i].which);
    f->born = es->clock + 0.12f * (float)i;
    /* Not yet aimed, and whether its leaves are autumn's. */
    f->rgba[0] = 1;
    f->rgba[1] = (uint8_t)(tree[i].autumn ? 1 : 0);
    {
      /* Its stump: aimed nowhere, and left standing (FX_FELL_STANDS). */
      float y = f->pos[1];
      f = fxSpot(es, es->felled, FX_FELLED, x, y, z);
      f->heading = tree[i].heading;
      f->scale = tree[i].scale;
      f->param = (uint8_t)(SCENE3D_TREE_FELLED + tree[i].stump);
      f->born = es->clock + 0.12f * (float)i;
      f->rgba[2] = FX_FELL_STANDS;
    }
  }
}

/* A felled tree at ultra quality not yet aimed: it falls away from an
 * explosion seen by it a moment ago, or the way it faced where there was
 * none, and leaves are shaken from its crown as it goes and more where it
 * comes down. */
static void fxAimFelled(Scene3dEntityState *es, FxSpot *f) {
  float best = 1.4f * 1.4f, fx, fz, crown, delay;
  bool autumn = f->rgba[1] != 0;
  int i, from = -1;
  f->rgba[0] = 0;
  for (i = 0; i < FX_BANGS; i++) {
    float dx = es->bang[i].x - f->pos[0], dz = es->bang[i].z - f->pos[2];
    if (es->bang[i].seenAt <= 0.0f || es->clock - es->bang[i].seenAt > 1.5f ||
        dx * dx + dz * dz >= best) {
      continue;
    }
    best = dx * dx + dz * dz;
    from = i;
  }
  if (from >= 0) {
    float dx = f->pos[0] - es->bang[from].x, dz = f->pos[2] - es->bang[from].z;
    if (dx * dx + dz * dz > 1e-4f) {
      /* Mostly away from it, each a little its own way. */
      f->heading = atan2f(dx, -dz) + remainderf(f->heading, 0.9f);
    }
  }
  fx = sinf(f->heading);
  fz = -cosf(f->heading);
  crown = 0.55f * f->scale;
  delay = f->born - es->clock;
  fxLeaves(es, f->pos[0], f->pos[1] + crown + 0.10f, f->pos[2], delay + 0.05f,
           autumn);
  fxLeaves(es, f->pos[0] + fx * crown * 0.5f, f->pos[1] + crown * 0.8f,
           f->pos[2] + fz * crown * 0.5f, delay + FX_FELL_TIME * 0.6f, autumn);
  fxLeaves(es, f->pos[0] + fx * crown, f->pos[1] + 0.18f, f->pos[2] + fz * crown,
           delay + FX_FELL_TIME, autumn);
}

/* A forest square in view has become open ground: its trees fall, the ones
 * that were drawn on it, which in a forest's middle are three crowns larger
 * than the trees at its edge. */
static void fxFellTrees(Scene3dEntityState *es, const OverviewMap *om, int mx,
                        int my, const uint8_t *heights) {
  Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
  int count, i;
  uint32_t firs = 0u;
  count = scene3dGroundForestWasRoofed(om, mx, my)
              ? scene3dGroundRoofTreesAtIn(es->treeSlots, mx, my, tree)
              : scene3dGroundTreesAtIn(es->treeSlots, mx, my, tree);
  /* A tree from the skin's files falls whole in either look, as does a
     built-in round tree; a built-in fir snaps off over its stump. */
  for (i = 0; i < count && (es->treeTold ? es->treeFirs : es->miniature);
       i++) {
    if (!((es->treeGiven >> tree[i].variant) & 1u)) firs |= 1u << i;
  }
  if (firs != 0u) fxFellUltraTrees(es, om, mx, my, heights, ~firs);
  for (i = 0; i < count; i++) {
    float x = (float)mx + tree[i].fx, z = (float)my + tree[i].fz;
    FxSpot *f;
    if ((firs >> i) & 1u) continue;
    f = fxSpot(es, es->felled, FX_FELLED, x, fxHeightAt(es, heights, x, z), z);
    f->heading = tree[i].heading;
    f->scale = tree[i].scale;
    f->param = (uint8_t)tree[i].variant;
    /* One after another, not all at once. */
    f->born = es->clock + 0.12f * (float)i;
  }
}

/* A wall in view has been knocked down or broken: bits fly and dust rises. */
static void fxBreakWall(Scene3dEntityState *es, int mx, int my,
                        const uint8_t *heights, bool whole) {
  float x = (float)mx + 0.5f, z = (float)my + 0.5f;
  float y = fxHeightAt(es, heights, x, z);
  FxSpot *d = fxSpot(es, es->debris, FX_DEBRIS, x, y + (whole ? 0.45f : 0.20f), z);
  int i;
  memcpy(d->rgba, es->colours.kBrick, 4);
  d->heading = fxRandom(es) * TWO_PI_F;
  for (i = 0; i < 3; i++) {
    fxAddPuff(es, x + (fxRandom(es) - 0.5f) * 0.5f, y + 0.25f + 0.2f * fxRandom(es),
              z + (fxRandom(es) - 0.5f) * 0.5f, 0.30f, 0.30f, 1.1f,
              es->colours.kGrit);
  }
}

/* A pillbox in view has lost armour, from `from` to `to`: each piece of its
 * wall that comes down (scene3dModelPillWallTop) has its top broken off,
 * which tumbles off the wall outwards with chips of it and dust. */
static void fxKnockPill(Scene3dEntityState *es, int mx, int my,
                        const uint8_t *heights, int from, int to) {
  float cx = (float)mx + 0.5f, cz = (float)my + 0.5f;
  float base = fxHeightAt(es, heights, cx, cz);
  float hurtWas = (float)(SCENE3D_PILL_DAMAGE_MAX - from) /
                  (float)SCENE3D_PILL_DAMAGE_MAX;
  float hurtNow = (float)(SCENE3D_PILL_DAMAGE_MAX - to) /
                  (float)SCENE3D_PILL_DAMAGE_MAX;
  int i, falls = 0;
  for (i = 0; i < 8; i++) {
    float was = scene3dModelPillWallTop(i, hurtWas);
    float now = scene3dModelPillWallTop(i, hurtNow);
    float lost = was - now;
    /* The middle of the piece's outside, round from +x towards +z. */
    float turn = (45.0f + 45.0f * (float)i) * (TWO_PI_F / 360.0f);
    float ox = cosf(turn), oz = sinf(turn);
    float r = SCENE3D_PILL_WALL_RADIUS * 0.68f;
    FxSpot *c;
    if (lost < 0.04f) continue;
    c = fxSpot(es, es->chunk, FX_CHUNKS, cx + ox * r, base + now, cz + oz * r);
    /* Facing out, the way it falls. */
    c->heading = atan2f(ox, -oz);
    c->scale = fxClamp01(lost / (SCENE3D_PILL_CHUNK_HEIGHT * 1.25f));
    if (c->scale < 0.5f) c->scale = 0.5f;
    c->born = es->clock + 0.06f * (float)falls;
    c->param = (uint8_t)(fxRandom(es) * 255.0f);
    memcpy(c->rgba, es->colours.kConcrete, 4);
    {
      /* Chips off it and dust where it broke. */
      FxSpot *d = fxSpot(es, es->debris, FX_DEBRIS, cx + ox * r,
                         base + now + 0.04f, cz + oz * r);
      int k, puffs = fxFewEffects(es) ? 1 : fxFull(es) ? 3 : 2;
      memcpy(d->rgba, es->colours.kConcrete, 4);
      d->heading = fxRandom(es) * TWO_PI_F;
      d->scale = 0.6f;
      for (k = 0; k < puffs; k++) {
        FxPuff *f = fxAddPuff(es, cx + ox * (r + 0.08f * (float)k),
                              base + now + 0.06f,
                              cz + oz * (r + 0.08f * (float)k), 0.22f, 0.25f,
                              0.8f, es->colours.kDust);
        f->scale = 0.7f;
      }
    }
    falls++;
  }
}

static void fxGroundPuffs(Scene3dEntityState *es, float x, float y, float z,
                          Scene3dGroundKind kind, int count, float reach);

/* A square in view has become forest: the trees the ground now has on it
 * grow up out of it (scene3dEntitiesGrowingIn). */
static void fxGrowTrees(Scene3dEntityState *es, int mx, int my,
                        const uint8_t *heights) {
  float cx = (float)mx + 0.5f, cz = (float)my + 0.5f;
  FxSpot *g = fxSpot(es, es->grow, SCENE3D_GROWING_MAX, cx,
                     fxHeightAt(es, heights, cx, cz), cz);
  g->heading = 0.0f;
  g->scale = 1.0f;
}

int scene3dEntitiesGrowingIn(const Scene3dEntityState *state,
                             float (*grow)[4], int max) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int i, count = 0;
  for (i = 0; i < SCENE3D_GROWING_MAX && count < max; i++) {
    const FxSpot *g = &es->grow[i];
    float t;
    if (!g->used) continue;
    t = fxClamp01((es->clock - g->born) / FX_GROW_TIME);
    if (t >= 1.0f) continue;
    /* Quickly out of the ground, slowing as they reach their height. */
    t = 1.0f - (1.0f - t) * (1.0f - t);
    grow[count][0] = g->pos[0] - 0.5f;
    grow[count][1] = g->pos[2] - 0.5f;
    grow[count][2] = FX_GROW_FROM + (1.0f - FX_GROW_FROM) * t;
    grow[count][3] = g->pos[1];
    count++;
  }
  return count;
}

/* Whether ground of this kind holds water: river, deep sea, a boat's
 * square and a bridge's. */
static bool fxKindHoldsWater(uint8_t kind) {
  return kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_DEEP_SEA ||
         kind == SCENE3D_GROUND_BOAT || kind == SCENE3D_GROUND_BRIDGE;
}

/* Whether a square's ground holds water the 3D view draws: river, deep
 * sea, a boat's square, a bridge's and a pillbox's standing in water. */
static bool fxWaterSquare(const OverviewMap *om, int mx, int my) {
  Scene3dGroundKind kind;
  if (offMap(mx, my)) return false;
  kind = scene3dGroundKindOfTile(
      scene3dGroundTileBeneath(om->tile[mx][my], om->under[mx][my]));
  return kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_DEEP_SEA ||
         kind == SCENE3D_GROUND_BOAT || kind == SCENE3D_GROUND_BRIDGE;
}

/* The records of squares filling, as scene3d_flood.h takes them: count of
 * them, and for each the slot of es->flood it is. */
static int fxFloodSquares(const Scene3dEntityState *es,
                          Scene3dFloodSquare sq[SCENE3D_FLOODING_MAX],
                          int slot[SCENE3D_FLOODING_MAX]) {
  int i, n = 0;
  for (i = 0; i < SCENE3D_FLOODING_MAX; i++) {
    if (!es->flood[i].used) continue;
    sq[n].x = es->flood[i].mx;
    sq[n].y = es->flood[i].my;
    sq[n].born = es->flood[i].born;
    sq[n].speed = es->flood[i].speed;
    sq[n].sides = es->flood[i].sides;
    sq[n].basin = es->flood[i].basin;
    sq[n].road = es->flood[i].road;
    slot[n] = i;
    n++;
  }
  return n;
}

/* Works the records' times and ends out again, after they change. */
static void fxFloodRefresh(Scene3dEntityState *es) {
  Scene3dFloodSquare sq[SCENE3D_FLOODING_MAX];
  int slot[SCENE3D_FLOODING_MAX];
  float t[SCENE3D_FLOODING_MAX][9], end[SCENE3D_FLOODING_MAX];
  int n, k, p;
  n = fxFloodSquares(es, sq, slot);
  if (n > 0) {
    scene3dFloodTimes(sq, n, t);
    scene3dFloodEnds(sq, n, (const float (*)[9])t, end);
  }
  for (k = 0; k < n; k++) {
    for (p = 0; p < 9; p++) es->flood[slot[k]].time[p] = t[k][p];
    es->flood[slot[k]].end = end[k];
  }
  es->floodRevision++;
}

/* Forgets the records whose bodies have stopped playing. */
static void fxFloodPrune(Scene3dEntityState *es) {
  bool gone = false;
  int i;
  for (i = 0; i < SCENE3D_FLOODING_MAX; i++) {
    if (es->flood[i].used && es->flood[i].end <= es->clock) {
      es->flood[i].used = false;
      gone = true;
    }
  }
  if (gone) es->floodRevision++;
}

/* Notes that square (x, y) in sight has just become water. */
static void fxNoteWet(Scene3dEntityState *es, int x, int y) {
  int i = es->wetSinceNext;
  es->wetSince[i].x = (uint8_t)x;
  es->wetSince[i].y = (uint8_t)y;
  es->wetSince[i].set = 1;
  es->wetSince[i].at = es->clock;
  es->wetSinceNext = (i + 1) % FX_WET_SINCE;
}

/* Whether square (x, y) was seen becoming water at `since` or later. */
static bool fxWetSince(const Scene3dEntityState *es, int x, int y,
                       float since) {
  int i;
  for (i = 0; i < FX_WET_SINCE; i++) {
    if (es->wetSince[i].set && es->wetSince[i].x == x &&
        es->wetSince[i].y == y && es->wetSince[i].at >= since) {
      return true;
    }
  }
  return false;
}

/* The slot of the record for square (x, y) that is playing, or -1. */
static int fxFloodSlotOf(const Scene3dEntityState *es, int x, int y) {
  int i;
  for (i = 0; i < SCENE3D_FLOODING_MAX; i++) {
    if (es->flood[i].used && es->flood[i].mx == x && es->flood[i].my == y) {
      return i;
    }
  }
  return -1;
}

/* A square in view has filled with water (a crater become river), or has
 * changed beside a square filling so that it holds water it did not (a road
 * become a bridge over the new river): the drawer plays the water coming in
 * over it. The water comes from the neighbours in sight that hold water the
 * body was not the cause of: water that was there before the body this
 * square joins began filling, by the view's own record of when it saw each
 * square become water, or a boat's square, which always floats on water;
 * never a square filling, or filling at this same look (`filling`). And it
 * comes from any square still filling it shares an edge with, in one body
 * with that one. With neither, it is simply water at once. A square already
 * playing keeps its record. */
static void fxFloodSquare(
    Scene3dEntityState *es, const OverviewMap *om, int mx, int my, bool road,
    const uint8_t *heights,
    const uint8_t filling[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE / 8]) {
  bool water[3][3], basin[3][3];
  uint8_t sides;
  float start = es->clock;
  int dx, dy, i, slot, joined = -1;
  fxFloodPrune(es);
  if (fxFloodSlotOf(es, mx, my) >= 0) return;
  /* The square still filling beside it that turned last, which it joins,
     and when the body it joins began. */
  for (i = 0; i < SCENE3D_FLOODING_MAX; i++) {
    int ox = mx - (int)es->flood[i].mx, oy = my - (int)es->flood[i].my;
    if (!es->flood[i].used || abs(ox) + abs(oy) != 1) continue;
    if (joined < 0 || es->flood[i].born > es->flood[joined].born) joined = i;
  }
  if (joined >= 0) {
    Scene3dFloodSquare sq[SCENE3D_FLOODING_MAX];
    int slots[SCENE3D_FLOODING_MAX], body[SCENE3D_FLOODING_MAX];
    int n = fxFloodSquares(es, sq, slots), k, at = -1;
    scene3dFloodBodies(sq, n, body);
    for (k = 0; k < n; k++) {
      if (slots[k] == joined) at = k;
    }
    for (k = 0; k < n && at >= 0; k++) {
      if (body[k] == body[at] && sq[k].born < start) start = sq[k].born;
    }
  }
  for (dx = -1; dx <= 1; dx++) {
    for (dy = -1; dy <= 1; dy++) {
      int x = mx + dx, y = my + dy;
      Scene3dGroundKind kind;
      bool boat;
      if (offMap(x, y) || (dx == 0 && dy == 0)) {
        water[dx + 1][dy + 1] = basin[dx + 1][dy + 1] = false;
        continue;
      }
      kind = scene3dGroundKindOfTile(
          scene3dGroundTileBeneath(om->tile[x][y], om->under[x][y]));
      boat = kind == SCENE3D_GROUND_BOAT;
      water[dx + 1][dy + 1] =
          fxInSight(om, x, y) && fxWaterSquare(om, x, y) &&
          (boat || ((filling[x][y >> 3] & (1u << (y & 7))) == 0 &&
                    fxFloodSlotOf(es, x, y) < 0 &&
                    !fxWetSince(es, x, y, start)));
      basin[dx + 1][dy + 1] =
          fxWaterSquare(om, x, y) ||
          scene3dGroundKindOfTile(om->tile[x][y]) == SCENE3D_GROUND_CRATER;
    }
  }
  sides = scene3dFloodSides((const bool (*)[3])water);
  if (sides == 0 && joined < 0) return;
  /* With every record playing, this square is simply water at once: taking
     one that is playing would end its square's water mid-way. */
  slot = -1;
  for (i = 0; i < SCENE3D_FLOODING_MAX && slot < 0; i++) {
    if (!es->flood[i].used) slot = i;
  }
  if (slot < 0) return;
  es->flood[slot].speed =
      joined >= 0 ? scene3dFloodSpeedAfter(es->flood[joined].speed,
                                           es->clock - es->flood[joined].born)
                  : SCENE3D_FLOOD_SPEED;
  es->flood[slot].used = true;
  es->flood[slot].mx = (uint8_t)mx;
  es->flood[slot].my = (uint8_t)my;
  es->flood[slot].sides = sides;
  es->flood[slot].basin = scene3dFloodNeighbours((const bool (*)[3])basin);
  es->flood[slot].road = road;
  es->flood[slot].born = es->clock;
  es->flood[slot].ground =
      fxHeightAt(es, heights, (float)mx + 0.5f, (float)my + 0.5f);
  fxFloodRefresh(es);
}

/* Whether square (x, y) is beside (any of its eight neighbours) a square
 * filling, or one filling at this same look. */
static bool fxBesideFlood(
    const Scene3dEntityState *es, int x, int y,
    const uint8_t filling[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE / 8]) {
  int dx, dy;
  for (dx = -1; dx <= 1; dx++) {
    for (dy = -1; dy <= 1; dy++) {
      int nx = x + dx, ny = y + dy;
      if ((dx == 0 && dy == 0) || offMap(nx, ny)) continue;
      if ((filling[nx][ny >> 3] & (1u << (ny & 7))) != 0 ||
          fxFloodSlotOf(es, nx, ny) >= 0) {
        return true;
      }
    }
  }
  return false;
}

int scene3dEntitiesFloodingIn(const Scene3dEntityState *state,
                              float (*flood)[4], int max) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int i, p, count = 0;
  if (!fxFull(es) || max <= 0) return 0;
  for (i = 0; i < SCENE3D_FLOODING_MAX && count < max; i++) {
    float *at = flood[count * SCENE3D_FLOOD_ROWS];
    float *when = flood[count * SCENE3D_FLOOD_ROWS + 1];
    if (!es->flood[i].used || es->flood[i].end <= es->clock) continue;
    at[0] = (float)es->flood[i].mx;
    at[1] = (float)es->flood[i].my;
    at[2] = (float)es->flood[i].sides + 256.0f * (float)es->flood[i].basin;
    at[3] = es->flood[i].ground;
    /* The nine times, from now: below 0 reached that long ago. */
    for (p = 0; p < 9; p++) {
      when[p] = es->flood[i].time[p] >= SCENE3D_FLOOD_NEVER
                    ? SCENE3D_FLOOD_NEVER
                    : es->flood[i].time[p] - es->clock;
    }
    when[9] = es->flood[i].speed;
    when[10] = es->flood[i].end - es->clock;
    when[11] = es->clock - es->flood[i].born;
    count++;
  }
  return count;
}

int scene3dEntitiesFloodMapIn(const Scene3dEntityState *state,
                              float (*texel)[4], int *x, int *y,
                              float *clock, uint32_t *revision) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  Scene3dFloodSquare sq[SCENE3D_FLOODING_MAX];
  int slot[SCENE3D_FLOODING_MAX];
  float t[SCENE3D_FLOODING_MAX][9], ground[SCENE3D_FLOODING_MAX];
  bool play[SCENE3D_FLOODING_MAX];
  int n, k, p, count = 0, lowX = MAP_ARRAY_SIZE, lowY = MAP_ARRAY_SIZE;
  *clock = es->clock;
  if (!fxFull(es)) return 0;
  n = fxFloodSquares(es, sq, slot);
  for (k = 0; k < n; k++) {
    play[k] = es->flood[slot[k]].end > es->clock;
    if (!play[k]) continue;
    count++;
    if (sq[k].x < lowX) lowX = sq[k].x;
    if (sq[k].y < lowY) lowY = sq[k].y;
  }
  if (count == 0) return 0;
  /* The window starts a ring short of the squares furthest north and west,
     so that the ground round them is in it too. */
  lowX -= SCENE3D_FLOOD_MAP_RING;
  lowY -= SCENE3D_FLOOD_MAP_RING;
  if (*revision == es->floodRevision && *x == lowX && *y == lowY) {
    return count;
  }
  *x = lowX;
  *y = lowY;
  *revision = es->floodRevision;
  for (k = 0; k < n; k++) {
    for (p = 0; p < 9; p++) t[k][p] = es->flood[slot[k]].time[p];
    ground[k] = es->flood[slot[k]].ground;
  }
  if (texel != NULL) {
    scene3dFloodMapFill(sq, n, (const float (*)[9])t, ground, play, lowX, lowY,
                        texel);
  }
  return count;
}

/* The colour the pillbox `tile` on (mx, my) was drawn in at the last look:
 * the one the host gave for its square, else its tile's own. */
static void fxPillDrawnColour(const Scene3dEntityState *es, int mx, int my,
                              uint8_t tile, uint8_t rgba[4]) {
  int i;
  if (scene3dGroundItemColourIn(es->ground, mx, my, rgba)) return;
  for (i = 0; i < es->pillHostCount; i++) {
    if (es->pillHost[i].mx == mx && es->pillHost[i].my == my) {
      memcpy(rgba, es->pillHost[i].rgba, 4);
      return;
    }
  }
  if (!scene3dGroundPillColour(tile, rgba)) {
    memcpy(rgba, kScene3dColourPlain, 4);
  }
}

/* Keeps the host's colour for each square with a pillbox on it now: the
 * ones its list gives, and those it gave before for a pillbox still
 * standing, unless the map is new. None when the host gives no colours. */
static void fxNotePillColours(Scene3dEntityState *es, const OverviewMap *om,
                              bool first) {
  const Scene3dGroundItemColour *list;
  int count = scene3dGroundItemColoursIn(es->ground, &list);
  int i, k, n = 0;
  if (first || count <= 0) es->pillHostCount = 0;
  for (i = 0; i < es->pillHostCount; i++) {
    const Scene3dGroundItemColour *c = &es->pillHost[i];
    if (scene3dGroundPillOfTile(om->tile[c->mx][c->my], NULL, NULL)) {
      es->pillHost[n++] = *c;
    }
  }
  es->pillHostCount = n;
  for (i = 0; i < count && i < SCENE3D_GROUND_ITEM_COLOURS; i++) {
    const Scene3dGroundItemColour *c = &list[i];
    if (!scene3dGroundPillOfTile(om->tile[c->mx][c->my], NULL, NULL)) {
      continue;
    }
    for (k = 0; k < es->pillHostCount; k++) {
      if (es->pillHost[k].mx == c->mx && es->pillHost[k].my == c->my) break;
    }
    if (k == es->pillHostCount) {
      if (k >= SCENE3D_GROUND_ITEM_COLOURS) continue;
      es->pillHostCount++;
    }
    es->pillHost[k] = *c;
  }
}

/* A dead pillbox in view has gone from square (mx, my) as a tank whose
 * middle is (tx, tz) drove over it: it folds down into the tank, sinking as
 * it goes, with dust off the square, in rgba, the colour it was drawn in. */
static void fxPickUpPill(Scene3dEntityState *es, const OverviewMap *om,
                         int mx, int my, const uint8_t *heights,
                         const uint8_t rgba[4], float tx, float tz) {
  float cx = (float)mx + 0.5f, cz = (float)my + 0.5f;
  int i, slot = 0;
  for (i = 0; i < FX_PICKUPS; i++) {
    if (!es->pickup[i].used) {
      slot = i;
      break;
    }
    if (es->pickup[i].born < es->pickup[slot].born) slot = i;
  }
  es->pickup[slot].used = true;
  es->pickup[slot].x = cx;
  es->pickup[slot].y = fxHeightAt(es, heights, cx, cz);
  es->pickup[slot].z = cz;
  es->pickup[slot].tx = tx;
  es->pickup[slot].tz = tz;
  es->pickup[slot].born = es->clock;
  memcpy(es->pickup[slot].rgba, rgba, 4);
  fxGroundPuffs(es, cx, es->pickup[slot].y, cz,
                kindAt(om, cx, cz), 3, 0.30f);
}

/* Compares what stands on each square with the last look and starts what a
 * change in sight sets off. A square counts only if it has been in sight for
 * FX_LOOKS_SEEN looks and still is. One that has just come into sight is
 * often changed a moment later, as the server sends what happened there
 * while nobody was looking: that is the memory being put right, not anything
 * happening. So is a great many squares changing at once. */
/* ---- fresh craters ---- */

static int puffStage(float part);

/* Whether a fresh crater smokes: with more than the fewest effects (medium
 * quality and up), where a damaged tank and a pillbox smoke too, unless the
 * skin turns it off (CraterSmoke=Off). The one place that decides. */
static bool fxCraterSmokeOn(const Scene3dEntityState *es) {
  return !fxFewEffects(es) &&
         (es->aliveOff & SCENE3D_ALIVE_CRATER_SMOKE) == 0;
}

/* The source already smoking on the patch of craters that square (mx, my)
 * is part of, or NULL: the patch is every crater reached from the square
 * side to side, as craters are drawn joined, followed FX_PATCH_MOST squares
 * out at most. */
static FxSmoulder *fxSmoulderOfPatch(Scene3dEntityState *es,
                                     const OverviewMap *om, int mx, int my) {
  uint8_t qx[FX_PATCH_MOST], qy[FX_PATCH_MOST];
  int head = 0, tail = 0, i, k;
  qx[tail] = (uint8_t)mx;
  qy[tail] = (uint8_t)my;
  tail++;
  while (head < tail) {
    static const int kSide[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    int x = qx[head], y = qy[head];
    head++;
    for (i = 0; i < FX_SMOULDERS; i++) {
      if (es->smoulder[i].used && es->smoulder[i].mx == x &&
          es->smoulder[i].my == y) {
        return &es->smoulder[i];
      }
    }
    for (k = 0; k < 4 && tail < FX_PATCH_MOST; k++) {
      int nx = x + kSide[k][0], ny = y + kSide[k][1];
      bool known = false;
      if (nx < 0 || ny < 0 || nx >= MAP_ARRAY_SIZE || ny >= MAP_ARRAY_SIZE ||
          scene3dGroundKindOfTile(om->tile[nx][ny]) != SCENE3D_GROUND_CRATER) {
        continue;
      }
      for (i = 0; i < tail && !known; i++) {
        known = qx[i] == nx && qy[i] == ny;
      }
      if (known) continue;
      qx[tail] = (uint8_t)nx;
      qy[tail] = (uint8_t)ny;
      tail++;
    }
  }
  return NULL;
}

/* Square (mx, my), in sight, has been seen to become a crater: it joins the
 * source smoking on its patch, or with none starts one, and kicks up earth
 * and a little dust. */
static void fxFreshCrater(Scene3dEntityState *es, const OverviewMap *om,
                          const uint8_t *heights, int mx, int my) {
  float cx = (float)mx + 0.5f, cz = (float)my + 0.5f;
  float y = fxHeightAt(es, heights, cx, cz);
  FxSmoulder *s = fxSmoulderOfPatch(es, om, mx, my);
  int i;
  if (s == NULL) {
    s = &es->smoulder[0];
    for (i = 0; i < FX_SMOULDERS; i++) {
      if (!es->smoulder[i].used) {
        s = &es->smoulder[i];
        break;
      }
      /* None free: the one with least left gives way. */
      if (es->smoulder[i].fresh < s->fresh) s = &es->smoulder[i];
    }
    memset(s, 0, sizeof(*s));
    s->used = true;
    s->mx = (uint8_t)mx;
    s->my = (uint8_t)my;
    s->born = es->clock;
    s->kicked = es->clock - FX_SMOULDER_KICK;
    s->pos[0] = cx;
    s->pos[1] = y;
    s->pos[2] = cz;
    s->seed = fxHash((uint32_t)mx, (uint32_t)my,
                     (uint32_t)(es->clock * 16.0f));
  }
  s->fresh = es->clock;
  s->sum[0] += cx;
  s->sum[1] += cz;
  s->squares++;
  if (es->clock - s->kicked >= FX_SMOULDER_KICK) {
    FxSpot *d = fxSpot(es, es->debris, FX_DEBRIS, cx, y + 0.02f, cz);
    memcpy(d->rgba, es->colours.kEarth, 4);
    d->heading = fxRandom(es) * TWO_PI_F;
    d->scale = 0.5f;
    for (i = 0; i < 2; i++) {
      FxPuff *f = fxAddPuff(es, cx + (fxRandom(es) - 0.5f) * 0.4f, y + 0.08f,
                            cz + (fxRandom(es) - 0.5f) * 0.4f, 0.30f, 0.45f,
                            0.7f, es->colours.kDust);
      f->scale = 0.6f;
      f->thin = 0.2f;
    }
    s->kicked = es->clock;
  }
}

int scene3dEntitiesCraterSmokesIn(const Scene3dEntityState *state,
                                  float (*at)[2], int max) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int i, n = 0;
  for (i = 0; i < FX_SMOULDERS; i++) {
    if (!es->smoulder[i].used) continue;
    if (at != NULL && n < max) {
      at[n][0] = es->smoulder[i].pos[0];
      at[n][1] = es->smoulder[i].pos[2];
    }
    n++;
  }
  return n;
}

/* The fresh craters' smoke: every wisp and roll of dust is worked out from
 * its source's age and a hash, so nothing is kept of them and a build that
 * moves no time on places them exactly as the one before. */
static void fxDrawSmoulders(Scene3dEntityState *es, const OverviewMap *om,
                            const uint8_t *heights, float dt,
                            Scene3dPlacement *out, int maxOut, int *count,
                            Scene3dPlacement *spare) {
  int wisps = fxDetail(es)->effects >= SCENE3D_EFFECTS_HIGH ? 3 : 2;
  int i, k;
  for (i = 0; i < FX_SMOULDERS; i++) {
    FxSmoulder *s = &es->smoulder[i];
    float since, run;
    bool crowd = false;
    if (!s->used) continue;
    since = es->clock - s->fresh;
    if (!fxCraterSmokeOn(es) || since >= FX_SMOULDER_LIFE || since < 0.0f ||
        (om != NULL && scene3dGroundKindOfTile(om->tile[s->mx][s->my]) !=
                           SCENE3D_GROUND_CRATER)) {
      /* Done, or the square is a crater no more (filled, or built on). */
      s->used = false;
      continue;
    }
    if (dt > 0.0f && s->squares > 0) {
      /* Towards the middle of its fresh squares. */
      float ease = 1.0f - expf(-dt * FX_SMOULDER_EASE);
      s->pos[0] += (s->sum[0] / (float)s->squares - s->pos[0]) * ease;
      s->pos[2] += (s->sum[1] / (float)s->squares - s->pos[2]) * ease;
      s->pos[1] = fxHeightAt(es, heights, s->pos[0], s->pos[2]);
    }
    for (k = 0; k < es->clearCount && !crowd; k++) {
      float dx = es->clear[k][0] - s->pos[0], dz = es->clear[k][2] - s->pos[2];
      crowd = dx * dx + dz * dz < FX_SMOULDER_CROWD * FX_SMOULDER_CROWD;
    }
    run = es->clock - s->born;
    for (k = 0; k < wisps; k++) {
      float cycles = run / FX_SMOULDER_CYCLE + (float)k / (float)wisps;
      float turn = floorf(cycles), part = cycles - turn;
      /* When this wisp left: how long after the source began, and how long
         after a crater last joined it, which sets how strong it is. */
      float began = run - part * FX_SMOULDER_CYCLE;
      float after = since - part * FX_SMOULDER_CYCLE;
      float strength, thin;
      uint32_t h;
      Scene3dPlacement *p;
      if (began < 0.1f) continue;
      strength = 1.0f - (after > 0.0f ? after : 0.0f) / FX_SMOULDER_LIFE;
      if (strength <= 0.0f) continue;
      h = fxHash(s->seed, (uint32_t)k, (uint32_t)turn);
      /* Thick enough to be seen as it leaves, thinner as the crater cools,
         and never down to the last stage's trace until the very end. */
      thin = 0.40f * (1.0f - strength) + (crowd ? 0.25f : 0.0f);
      if (thin > 0.55f) thin = 0.55f;
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_PUFF,
                  puffStage(thin + (0.60f - thin) * part * part) +
                      (fxFull(es) ? SCENE3D_PUFF_SOFT : 0),
                  es->colours.kCraterSmoke);
      p->pos[0] = s->pos[0] + (fxHashUnit(h, 0) - 0.5f) * 0.24f +
                  FX_WIND_X * 0.30f * part * part +
                  0.04f * sinf(part * 5.0f + (float)k);
      p->pos[1] = s->pos[1] + 0.06f +
                  FX_SMOULDER_RISE * (0.8f + 0.4f * fxHashUnit(h, 16)) * part;
      p->pos[2] = s->pos[2] + (fxHashUnit(h, 8) - 0.5f) * 0.24f +
                  FX_WIND_Z * 0.30f * part * part;
      p->heading = fxHashUnit(h, 24) * TWO_PI_F;
      /* A puff's own size is small at its thick stages: this is what makes
         it a wisp half a square across by the time it is gone. */
      p->scale = (1.8f + 2.4f * part) * (0.7f + 0.3f * strength) *
                 (crowd ? 0.5f : 1.0f);
    }
    for (k = 0; k < 2 && !crowd && since < FX_SMOULDER_DUST; k++) {
      /* Dust rolling out low from where the newest crater is. */
      float part = since / FX_SMOULDER_DUST;
      uint32_t h = fxHash(s->seed, 97u + (uint32_t)k, (uint32_t)s->squares);
      float turn = fxHashUnit(h, 0) * TWO_PI_F + (float)k * 3.14159265f;
      float reach = 0.12f + 0.38f * part;
      Scene3dPlacement *p =
          fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_PUFF,
                  puffStage(0.20f + 0.80f * part) +
                      (fxFull(es) ? SCENE3D_PUFF_SOFT : 0),
                  es->colours.kDust);
      p->pos[0] = s->pos[0] + sinf(turn) * reach;
      p->pos[1] = s->pos[1] + 0.07f + 0.05f * part;
      p->pos[2] = s->pos[2] - cosf(turn) * reach;
      p->heading = fxHashUnit(h, 8) * TWO_PI_F;
      p->scale = 1.6f + 1.4f * part;
    }
  }
}

/* Whether any square in column mx of the map memory is marked live, which
 * every square in sight is (fxInSight). */
static bool fxColumnMayBeLive(const OverviewMap *om, int mx) {
  const uint8_t *flags = om->flags[mx];
  uint8_t any = 0;
  int my;
  for (my = 0; my < MAP_ARRAY_SIZE; my++) any |= flags[my];
  return (any & OVERVIEW_F_LIVE) != 0;
}

static void fxWatchGround(Scene3dEntityState *es, const OverviewMap *om,
                          const uint8_t *heights, const screenTanks *tanks) {
  struct {
    uint8_t x, y, what; /* 1 trees fall, 2 a wall falls, 3 a stump falls,
                           4 a pillbox's wall is knocked down, 5 a dead
                           pillbox is picked up, 6 trees grow, 7 a crater
                           fills with water */
    uint8_t from, to;   /* 4: the pillbox's armour before and after */
    uint8_t rgba[4];    /* 5: the colour the pillbox was drawn in */
    float   tx, tz;     /* 5: the middle of the tank that picked it up */
  } event[13];
  /* The squares that filled with water at this look, a bit each. */
  uint8_t filling[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE / 8];
  /* Craters become river and roads changing look at this look. */
  struct {
    uint8_t x, y;
    bool    follows;
  } flood[FX_FLOOD_EVENTS];
  /* Squares become craters at this look (fxFreshCrater). */
  struct {
    uint8_t x, y;
  } crater[FX_CRATER_EVENTS];
  int x, y, events = 0, i, floods = 0, craters = 0;
  bool first = !es->haveKinds || om != es->kindMap || es->gap;
  bool counted = first || es->clock - es->kindLookAt >= FX_LOOK_EVERY;

  fxFloodPrune(es);
  if (!counted && om->generation == es->kindGeneration) return;
  es->kindMap = om;
  es->kindGeneration = om->generation;
  if (counted) es->kindLookAt = es->clock;
  es->haveKinds = true;
  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    bool columnLive = false;
    /* A column out of sight at the last look and now, with the same tiles:
       every square in it would be left as it is. */
    if (!first && !es->kindColumnLive[x] &&
        memcmp(es->lookTile[x], om->tile[x], MAP_ARRAY_SIZE) == 0 &&
        !fxColumnMayBeLive(om, x)) {
      continue;
    }
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      uint8_t before = es->kind[x][y];
      uint8_t was = (uint8_t)(before & FX_KIND_MASK);
      uint8_t tileWas = es->lookTile[x][y];
      uint8_t kind = (uint8_t)scene3dGroundKindOfTile(om->tile[x][y]);
      bool live = kind != SCENE3D_GROUND_UNSEEN && fxInSight(om, x, y);
      int looks = (before & FX_KIND_LOOKS) / FX_KIND_LOOK;
      bool watched = !first && (before & FX_KIND_LIVE) != 0 &&
                     looks >= FX_LOOKS_SEEN;

      if (live) columnLive = true;
      if (!live || first || !(before & FX_KIND_LIVE)) {
        looks = 0;
      } else if (counted && looks < 3) {
        looks++;
      }
      es->kind[x][y] = (uint8_t)(kind | (live ? FX_KIND_LIVE : 0) |
                                 (looks * FX_KIND_LOOK));
      es->lookTile[x][y] = om->tile[x][y];
      if (fxFull(es) && live && watched && !fxKindHoldsWater(was) &&
          fxKindHoldsWater(kind)) {
        fxNoteWet(es, x, y);
      }
      if (fxFull(es) && live && watched && tileWas != om->tile[x][y] &&
          floods < FX_FLOOD_EVENTS) {
        /* A crater become river, or a road whose look changes (one that
           may be a bridge now over water that has come beside it): the
           flood's own, kept apart from the other events so that any number
           of them at once all play. */
        if (was == SCENE3D_GROUND_CRATER && kind == SCENE3D_GROUND_RIVER) {
          flood[floods].x = (uint8_t)x;
          flood[floods].y = (uint8_t)y;
          flood[floods].follows = false;
          floods++;
        } else if ((was == SCENE3D_GROUND_ROAD ||
                    was == SCENE3D_GROUND_BRIDGE) &&
                   (kind == SCENE3D_GROUND_ROAD ||
                    kind == SCENE3D_GROUND_BRIDGE)) {
          flood[floods].x = (uint8_t)x;
          flood[floods].y = (uint8_t)y;
          flood[floods].follows = true;
          floods++;
        }
      }
      if (kind == SCENE3D_GROUND_PILL && was == SCENE3D_GROUND_PILL && live &&
          watched && tileWas != om->tile[x][y]) {
        /* A pillbox in sight that has lost armour. */
        int from = 0, to = 0;
        if (scene3dGroundPillOfTile(tileWas, &from, NULL) &&
            scene3dGroundPillOfTile(om->tile[x][y], &to, NULL) && to < from) {
          i = events < 13 ? events : 12;
          event[i].x = (uint8_t)x;
          event[i].y = (uint8_t)y;
          event[i].what = 4;
          event[i].from = (uint8_t)from;
          event[i].to = (uint8_t)to;
          events++;
        }
        continue;
      }
      if (fxFull(es) && !first && kind != was &&
          kind != SCENE3D_GROUND_UNSEEN && was != SCENE3D_GROUND_UNSEEN) {
        fxDropMarksOn(es, x, y);
      }
      if (kind == was || !live || !watched) continue;
      if (kind == SCENE3D_GROUND_CRATER &&
          !isWaterKind((Scene3dGroundKind)was) && fxCraterSmokeOn(es)) {
        /* Counted past the list's end, which marks a change too big to be
           a fight's. */
        if (craters < FX_CRATER_EVENTS) {
          crater[craters].x = (uint8_t)x;
          crater[craters].y = (uint8_t)y;
        }
        craters++;
      }
      if ((kind == SCENE3D_GROUND_BOAT && was == SCENE3D_GROUND_RIVER) ||
          (kind == SCENE3D_GROUND_RIVER && was == SCENE3D_GROUND_BOAT)) {
        /* A boat left where there was river, or taken from where it lay. */
        if (fxSplashesOn(es)) {
          fxNoteBoatSquare(es, x, y, kind == SCENE3D_GROUND_BOAT);
        }
      }
      if (was == SCENE3D_GROUND_PILL) {
        /* A dead pillbox gone from under a tank: the tank has picked it
           up. */
        int armour = 1, k;
        float tx = 0.0f, tz = 0.0f, best = 1e9f;
        scene3dGroundPillOfTile(tileWas, &armour, NULL);
        for (k = 0; armour == 0 && tanks != NULL &&
                    k < tanks->numTanksScreen && k < MAX_TANKS;
             k++) {
          const screenPosTank *t = &tanks->pos[k];
          float cx, cz, dx, dz;
          if (offMap(t->mx, t->my) ||
              !scene3dEntityTankFrame(t->frame, NULL, NULL)) {
            continue;
          }
          cx = (float)t->mx +
               ((float)t->wx + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
          cz = (float)t->my +
               ((float)t->wy + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
          dx = fabsf(cx - ((float)x + 0.5f));
          dz = fabsf(cz - ((float)y + 0.5f));
          if (dx > 0.5f + FX_PICKUP_REACH || dz > 0.5f + FX_PICKUP_REACH ||
              dx * dx + dz * dz >= best) {
            continue;
          }
          best = dx * dx + dz * dz;
          tx = cx;
          tz = cz;
        }
        if (best < 1e9f) {
          i = events < 13 ? events : 12;
          event[i].x = (uint8_t)x;
          event[i].y = (uint8_t)y;
          event[i].what = 5;
          fxPillDrawnColour(es, x, y, tileWas, event[i].rgba);
          event[i].tx = tx;
          event[i].tz = tz;
          events++;
        }
        continue;
      }
      i = events < 13 ? events : 12;
      event[i].x = (uint8_t)x;
      event[i].y = (uint8_t)y;
      if (was == SCENE3D_GROUND_FOREST) {
        event[i].what = 1;
      } else if (kind == SCENE3D_GROUND_FOREST) {
        event[i].what = 6;
      } else if (was == SCENE3D_GROUND_BUILDING &&
                 (kind == SCENE3D_GROUND_HALF_BUILDING ||
                  kind == SCENE3D_GROUND_RUBBLE)) {
        event[i].what = 2;
      } else if (was == SCENE3D_GROUND_HALF_BUILDING &&
                 kind == SCENE3D_GROUND_RUBBLE) {
        event[i].what = 3;
      } else {
        continue;
      }
      events++;
    }
    es->kindColumnLive[x] = columnLive;
  }
  fxNotePillColours(es, om, first);
  if (floods > 0) {
    memset(filling, 0, sizeof filling);
    for (i = 0; i < floods; i++) {
      if (!flood[i].follows) {
        filling[flood[i].x][flood[i].y >> 3] |=
            (uint8_t)(1u << (flood[i].y & 7));
      }
    }
    /* The craters first, in the order they lie, then the roads beside
       them, which join the bodies the craters make. */
    for (i = 0; i < floods; i++) {
      if (!flood[i].follows) {
        fxFloodSquare(es, om, flood[i].x, flood[i].y, false, heights,
                      (const uint8_t (*)[MAP_ARRAY_SIZE / 8])filling);
      }
    }
    for (i = 0; i < floods; i++) {
      if (flood[i].follows &&
          fxBesideFlood(es, flood[i].x, flood[i].y,
                        (const uint8_t (*)[MAP_ARRAY_SIZE / 8])filling)) {
        fxFloodSquare(es, om, flood[i].x, flood[i].y, true, heights,
                      (const uint8_t (*)[MAP_ARRAY_SIZE / 8])filling);
      }
    }
  }
  for (i = 0; i < craters && craters <= FX_CRATER_EVENTS; i++) {
    fxFreshCrater(es, om, heights, crater[i].x, crater[i].y);
  }
  if (events > 12) return;
  for (i = 0; i < events; i++) {
    if (event[i].what == 6) {
      fxGrowTrees(es, event[i].x, event[i].y, heights);
    } else if (event[i].what == 5) {
      /* A skin with PillPickUp Off has the pillbox gone at once. */
      if ((es->aliveOff & SCENE3D_ALIVE_PILL_PICKUP) != 0) continue;
      fxPickUpPill(es, om, event[i].x, event[i].y, heights, event[i].rgba,
                   event[i].tx, event[i].tz);
    } else if (event[i].what == 4) {
      fxKnockPill(es, event[i].x, event[i].y, heights, event[i].from,
                  event[i].to);
    } else if (event[i].what == 1) {
      /* A skin with BuildWork Off has its trees gone at once, with no fall
         and no leaves. */
      if ((es->aliveOff & SCENE3D_ALIVE_BUILD_WORK) != 0) continue;
      fxFellTrees(es, om, event[i].x, event[i].y, heights);
      fxScatter(es, om, heights, event[i].x, event[i].y,
                (float)event[i].x + 0.5f, (float)event[i].y + 0.5f);
    } else {
      fxBreakWall(es, event[i].x, event[i].y, heights, event[i].what == 2);
    }
  }
}

/* ---- builders ---- */

/* Which way builder `slot`, under his parachute at p, faces. The game flies
 * him straight at where he is going, but the lists round him to a game
 * pixel, so a step from one pixel to the next goes along a side of a square
 * or a diagonal whatever way he is flying. The way he flies is taken instead
 * from a place he flew over, from FX_CHUTE_SIGHT to FX_CHUTE_LINE behind
 * him, and he turns to it gently. `fresh` is a builder just seen, who is
 * turned straight to it the first time. */
static void fxBuilderFlying(Scene3dEntityState *es, int slot,
                            const Scene3dPlacement *p, float dt, bool fresh) {
  float dx, dz, flown;
  if (!es->builder[slot].chute) {
    es->builder[slot].flyX = p->pos[0];
    es->builder[slot].flyZ = p->pos[2];
    es->builder[slot].flyAimed = !fresh;
  }
  es->builder[slot].x = p->pos[0];
  es->builder[slot].z = p->pos[2];
  es->builder[slot].still = 0.0f;
  dx = p->pos[0] - es->builder[slot].flyX;
  dz = p->pos[2] - es->builder[slot].flyZ;
  flown = sqrtf(dx * dx + dz * dz);
  if (flown < FX_CHUTE_SIGHT) return;
  {
    float want = atan2f(dx, -dz);
    if (!es->builder[slot].flyAimed) {
      es->builder[slot].heading = want;
      es->builder[slot].flyAimed = true;
    } else {
      float gap = want - es->builder[slot].heading;
      while (gap > PI_F) gap -= TWO_PI_F;
      while (gap < -PI_F) gap += TWO_PI_F;
      es->builder[slot].heading += gap * (1.0f - expf(-FX_CHUTE_TURN * dt));
      while (es->builder[slot].heading > PI_F) {
        es->builder[slot].heading -= TWO_PI_F;
      }
      while (es->builder[slot].heading < -PI_F) {
        es->builder[slot].heading += TWO_PI_F;
      }
    }
  }
  if (flown > FX_CHUTE_LINE) {
    /* Drawn along behind him, so the way he flies follows a flight that
       bends. */
    es->builder[slot].flyX = p->pos[0] - dx * FX_CHUTE_LINE / flown;
    es->builder[slot].flyZ = p->pos[2] - dz * FX_CHUTE_LINE / flown;
  }
}

/* Which way a builder faces, which pose it is in and how its parachute
 * swings, from how it has moved since the last build. The lists give a
 * builder no name, so each is taken to be the nearest one remembered.
 * Returns the one it is taken to be, or -1 when there is no room to remember
 * it. */
static int fxBuilder(Scene3dEntityState *es, Scene3dPlacement *p, float dt) {
  int i, best = -1, spare = -1;
  float bestD = 2.0f * 2.0f;
  bool chute = p->kind == SCENE3D_MODEL_BUILDER_CHUTE;
  bool fresh = false;
  float dx, dz, moved;

  for (i = 0; i < FX_BUILDERS; i++) {
    float ex, ez, d;
    if (!es->builder[i].used) {
      if (spare < 0) spare = i;
      continue;
    }
    if (es->builder[i].claimed) continue;
    ex = es->builder[i].x - p->pos[0];
    ez = es->builder[i].z - p->pos[2];
    d = ex * ex + ez * ez;
    if (d < bestD) {
      bestD = d;
      best = i;
    }
  }
  if (best < 0) {
    if (spare < 0) return -1;
    best = spare;
    fresh = true;
    memset(&es->builder[best], 0, sizeof(es->builder[best]));
    es->builder[best].used = true;
    es->builder[best].x = p->pos[0];
    es->builder[best].z = p->pos[2];
  }
  es->builder[best].claimed = true;
  dx = p->pos[0] - es->builder[best].x;
  dz = p->pos[2] - es->builder[best].z;
  moved = sqrtf(dx * dx + dz * dz);
  if (chute) {
    fxBuilderFlying(es, best, p, dt, fresh);
  } else if (es->builder[best].chute) {
    /* Just landed: the step from where the lists had him under his
       parachute to where they have him on foot is not a way he walked, so
       he goes on facing the way he flew in. */
    es->builder[best].x = p->pos[0];
    es->builder[best].z = p->pos[2];
    es->builder[best].still = 0.0f;
  } else if (moved > 0.004f) {
    /* The list rounds to a game pixel, so the way it faces is taken from a
       step at least that long. */
    if (moved > 0.03f) {
      es->builder[best].heading = atan2f(dx, -dz);
      es->builder[best].x = p->pos[0];
      es->builder[best].z = p->pos[2];
      es->builder[best].walked += moved;
    }
    es->builder[best].still = 0.0f;
  } else {
    es->builder[best].still += dt;
  }
  p->heading = es->builder[best].heading;
  if (chute && es->landing == SCENE3D_LANDING_HOVER) {
    /* A craft holds itself level as it flies, bobbing a little and tipping
       gently, slower than a parachute swings. */
    p->pos[1] += FX_HOVER_BOB * sinf(es->clock * 2.1f + (float)best);
    p->roll = 0.05f * sinf(es->clock * 1.3f + (float)best);
    p->pitch = 0.035f * sinf(es->clock * 1.1f + 1.0f + (float)best);
  } else if (chute) {
    p->roll = 0.16f * sinf(es->clock * 2.3f + (float)best);
    p->pitch = 0.09f * sinf(es->clock * 1.7f + 1.0f + (float)best);
  } else if (es->builder[best].still > 0.12f &&
             es->builder[best].still <= FX_WORK_TIME &&
             es->builder[best].walked > 0.0f) {
    /* It walked here and has just stopped: it is at its work, which takes
       under a second. One that goes on standing is waiting for its tank,
       and one that has not been seen to walk anywhere was found standing. */
    p->param = (uint8_t)(fmodf(es->clock * 2.6f, 1.0f) < 0.5f
                             ? SCENE3D_BUILDER_WORK_A
                             : SCENE3D_BUILDER_WORK_B);
  } else if (es->builder[best].still > 0.06f) {
    p->param = SCENE3D_BUILDER_STAND;
  } else {
    /* A stride is two steps. */
    p->param = (uint8_t)(fmodf(es->builder[best].walked / 0.22f, 1.0f) < 0.5f
                             ? SCENE3D_BUILDER_WALK_A
                             : SCENE3D_BUILDER_WALK_B);
  }
  return best;
}

/* At ultra quality a builder walking on dry ground kicks up a little puff
 * of dust every FX_BUILDER_DUST squares. */
static void fxBuilderDust(Scene3dEntityState *es, const float *walked,
                          float *dustAt, const Scene3dPlacement *p,
                          Scene3dGroundKind kind) {
  const uint8_t *colour;
  FxPuff *d;
  if (*walked < *dustAt || *walked - *dustAt > 4.0f * FX_BUILDER_DUST) {
    *dustAt = *walked;
  }
  if (*walked - *dustAt < FX_BUILDER_DUST) return;
  *dustAt = *walked;
  switch (kind) {
    case SCENE3D_GROUND_GRASS:
      colour = es->colours.kEarthDust;
      break;
    case SCENE3D_GROUND_FOREST:
      colour = es->colours.kFloorDust;
      break;
    case SCENE3D_GROUND_ROAD:
    case SCENE3D_GROUND_RUBBLE:
    case SCENE3D_GROUND_CRATER:
      colour = es->colours.kRoadDust;
      break;
    default:
      return;
  }
  d = fxAddDust(es, p->pos[0], p->pos[1] + 0.01f, p->pos[2], 0.06f, 0.10f,
                0.8f, colour);
  d->scale = 0.28f;
  d->thin = 0.40f;
}

/* Dust kicked up off the ground at (x, y, z) by something coming down on
 * it: `count` puffs round it, `reach` squares out, in the dust every
 * quality draws, one less at low quality, and at ultra quality as many
 * again of the dust of the ground it is, low and wide. On water, rings of
 * ripples instead. */
static void fxGroundPuffs(Scene3dEntityState *es, float x, float y, float z,
                          Scene3dGroundKind kind, int count, float reach) {
  const uint8_t *colour = NULL;
  int i;
  switch (kind) {
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
    case SCENE3D_GROUND_BOAT:
      fxSpot(es, es->ripple, FX_RIPPLES, x, y + fxWaterLevelOf(es, kind), z);
      return;
    case SCENE3D_GROUND_GRASS:
      colour = es->colours.kEarthDust;
      break;
    case SCENE3D_GROUND_FOREST:
      colour = es->colours.kFloorDust;
      break;
    case SCENE3D_GROUND_SWAMP:
      colour = es->colours.kMud;
      break;
    case SCENE3D_GROUND_ROAD:
    case SCENE3D_GROUND_RUBBLE:
    case SCENE3D_GROUND_CRATER:
      colour = es->colours.kRoadDust;
      break;
    default:
      colour = es->colours.kDust;
      break;
  }
  if (fxFewEffects(es) && count > 1) count--;
  for (i = 0; i < count; i++) {
    float turn = ((float)i + 0.3f * fxRandom(es)) * TWO_PI_F / (float)count;
    FxPuff *d = fxAddPuff(es, x + sinf(turn) * reach, y + 0.05f,
                          z - cosf(turn) * reach, 0.12f, 0.30f, 0.8f,
                          kind == SCENE3D_GROUND_SWAMP ? es->colours.kMud
                                                       : es->colours.kDust);
    d->scale = 0.6f;
  }
  for (i = 0; fxFull(es) && i < count; i++) {
    float turn = ((float)i + 0.5f) * TWO_PI_F / (float)count;
    FxPuff *d = fxAddDust(es, x + sinf(turn) * reach * 1.4f, y + 0.01f,
                          z - cosf(turn) * reach * 1.4f, 0.05f, 0.16f, 1.0f,
                          colour);
    d->scale = 0.34f;
    d->thin = 0.35f;
  }
}

/* A builder on foot who was under his parachute in the last build has just
 * landed. For FX_LAND_DROP he is drawn coming down the last of the way under
 * it; then his parachute falls in round him (fxLandedDown). */
static void fxLanded(Scene3dEntityState *es, int slot, float heading) {
  es->builder[slot].landedAt = es->clock > 0.0f ? es->clock : 1e-6f;
  es->builder[slot].landHeading = heading;
}

/* The landing's drop is over: the parachute falls in behind him where he
 * stands, and dust is kicked up round his feet. */
static void fxLandedDown(Scene3dEntityState *es, int slot,
                         const Scene3dPlacement *p, Scene3dGroundKind kind) {
  FxSpot *c = fxSpot(es, es->canopy, FX_CANOPIES, p->pos[0], p->pos[1],
                     p->pos[2]);
  c->heading = es->builder[slot].landHeading;
  c->scale = 1.0f;
  es->builder[slot].landedAt = 0.0f;
  fxGroundPuffs(es, p->pos[0], p->pos[1], p->pos[2], kind, 3, 0.12f);
}

/* The craft that set a builder down at (x, y, z), his feet there, has done
 * so: a ring of dust and a ring of light spread round him on the ground,
 * and the craft, now empty, hovers a moment over him and rises away
 * (FX_LANDER_LIFE). */
static void fxHoverDown(Scene3dEntityState *es, int slot,
                        const Scene3dPlacement *p, Scene3dGroundKind kind) {
  FxSpot *c = fxSpot(es, es->lander, FX_LANDERS, p->pos[0], p->pos[1],
                     p->pos[2]);
  c->heading = es->builder[slot].landHeading;
  es->builder[slot].landedAt = 0.0f;
  fxGroundPuffs(es, p->pos[0], p->pos[1], p->pos[2], kind, 6, 0.16f);
  switch (kind) {
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
    case SCENE3D_GROUND_BOAT:
      /* fxGroundPuffs has rippled the water. */
      break;
    default: {
      FxSpot *r = fxSpot(es, es->ripple, FX_RIPPLES, p->pos[0], p->pos[1],
                         p->pos[2]);
      r->param = SCENE3D_RIPPLE_GENTLE;
      r->scale = 0.45f;
      break;
    }
  }
}

/* How high over the ground a builder riding a craft down is drawn, `age`
 * seconds after he was seen to land: from SCENE3D_CHUTE_HEIGHT, slowing as
 * the craft settles, to 0 at FX_HOVER_DROP. */
static float fxHoverDropHeight(float age) {
  float t = age / FX_HOVER_DROP, left;
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  left = 1.0f - t;
  return SCENE3D_CHUTE_HEIGHT * left * left * (1.0f + 2.0f * t);
}

/* ---- building ---- */

/* What a builder has made of a square that was `before` and is now `after`,
 * as tiles. Only a builder makes a square into a wall, a pillbox, a road, a
 * bridge or a boat, and only a builder gives a pillbox armour; forest that
 * becomes grass under him is trees he has cut down. */
static FxMake fxWhatIsMade(uint8_t before, uint8_t after) {
  Scene3dGroundKind was = scene3dGroundKindOfTile(before);
  Scene3dGroundKind now = scene3dGroundKindOfTile(after);
  if (was == SCENE3D_GROUND_UNSEEN || now == SCENE3D_GROUND_UNSEEN) {
    return FX_MAKE_NONE;
  }
  if (now == SCENE3D_GROUND_PILL) {
    int armourWas = 0, armourNow = 0;
    if (was != SCENE3D_GROUND_PILL) return FX_MAKE_PILL;
    scene3dGroundPillOfTile(before, &armourWas, NULL);
    scene3dGroundPillOfTile(after, &armourNow, NULL);
    return armourNow > armourWas ? FX_MAKE_REPAIR : FX_MAKE_NONE;
  }
  if (now == was) return FX_MAKE_NONE;
  switch (now) {
    case SCENE3D_GROUND_BUILDING:
      return FX_MAKE_WALL;
    case SCENE3D_GROUND_ROAD:
      return FX_MAKE_ROAD;
    case SCENE3D_GROUND_BRIDGE:
      return FX_MAKE_BRIDGE;
    case SCENE3D_GROUND_BOAT:
      return was == SCENE3D_GROUND_RIVER ? FX_MAKE_BOAT : FX_MAKE_NONE;
    case SCENE3D_GROUND_GRASS:
      return was == SCENE3D_GROUND_FOREST ? FX_MAKE_FARM : FX_MAKE_NONE;
    default:
      return FX_MAKE_NONE;
  }
}

static bool fxIsBoarded(uint8_t make) {
  return make == FX_MAKE_WALL || make == FX_MAKE_PILL;
}

/* How long the work on a square goes on. */
static float fxSiteLife(const FxSite *s) {
  return fxIsBoarded(s->make) ? FX_RAISE_TIME : FX_WORK_LIFE;
}

/* The top of a wall on square (mx, my), as the ground draws it: a wall stands
 * its full height above its square's own height, whatever the slope round
 * it. */
static float fxWallTop(const uint8_t *heights, int mx, int my) {
  float base = 0.0f;
  if (heights != NULL && mx >= 0 && my >= 0 && mx < MAP_ARRAY_SIZE &&
      my < MAP_ARRAY_SIZE) {
    base = (float)SCENE3D_HEIGHT_AT(heights, mx, my) * SCENE3D_HEIGHT_STEP;
  }
  return base + SCENE3D_WALL_HEIGHT;
}

/* Where the boarding round a square being built runs from and to: from the
 * lowest the ground is round what is built, so that none of it shows below
 * the boards, up to just over its top. A wall stands level from its square's
 * lowest corner; a pillbox is leaned over to lie along the slope, so its top
 * is as much higher on its uphill side. */
static void fxBoardedSpan(const Scene3dEntityState *es, const uint8_t *heights,
                          const FxSite *s, float *low, float *top) {
  float cx = (float)s->mx + 0.5f, cz = (float)s->my + 0.5f;
  int i;
  if (s->make == FX_MAKE_WALL) {
    float corner[4];
    scene3dGroundCornerHeights(heights, s->mx, s->my, corner);
    *low = corner[0];
    for (i = 1; i < 4; i++) {
      if (corner[i] < *low) *low = corner[i];
    }
    *top = fxWallTop(heights, s->mx, s->my) + 0.005f;
    if (*low > *top - SCENE3D_SCAFFOLD_COURSE) {
      *low = *top - SCENE3D_SCAFFOLD_COURSE;
    }
  } else {
    const float h = SCENE3D_SCAFFOLD_SMALL_HALF;
    float centre = fxHeightAt(es, heights, cx, cz);
    float lo = centre, hi = centre;
    for (i = 0; i < 4; i++) {
      float y = fxHeightAt(es, heights, cx + ((i & 1) ? h : -h),
                           cz + ((i & 2) ? h : -h));
      if (y < lo) lo = y;
      if (y > hi) hi = y;
    }
    *low = lo;
    *top = hi + SCENE3D_PILL_HEIGHT + 0.12f;
  }
}

/* The work going on at square (mx, my), or NULL. */
static FxSite *fxSiteAt(Scene3dEntityState *es, int mx, int my) {
  int i;
  for (i = 0; i < FX_SITES; i++) {
    if (es->site[i].used && es->site[i].mx == mx && es->site[i].my == my) {
      return &es->site[i];
    }
  }
  return NULL;
}

/* A builder on foot has stood on square (mx, my) since the last build, and
 * its tile has gone from `before` to `after` under him, or, with mineLaid,
 * a mine the map memory shows has appeared there. Starts the work on it if
 * that is something a builder makes. */
static void fxStartSite(Scene3dEntityState *es, const OverviewMap *om,
                        const uint8_t *heights, int mx, int my,
                        uint8_t before, uint8_t after, bool mineLaid) {
  FxMake make = mineLaid ? FX_MAKE_MINE : fxWhatIsMade(before, after);
  float cx = (float)mx + 0.5f, cz = (float)my + 0.5f;
  float y;
  FxSite *s = NULL;
  int i;

  if (make == FX_MAKE_NONE) return;
  /* A skin with BuildWork Off shows what he builds as it is at once: no
     boarding, no dust, no settling road. */
  if ((es->aliveOff & SCENE3D_ALIVE_BUILD_WORK) != 0) return;
  /* The same square again is the work on it started over; otherwise a free
     slot, or the oldest. */
  s = fxSiteAt(es, mx, my);
  for (i = 0; i < FX_SITES && s == NULL; i++) {
    if (!es->site[i].used) s = &es->site[i];
  }
  if (s == NULL) {
    s = &es->site[0];
    for (i = 1; i < FX_SITES; i++) {
      if (es->site[i].born < s->born) s = &es->site[i];
    }
  }
  memset(s, 0, sizeof(*s));
  s->used = true;
  s->mx = (uint8_t)mx;
  s->my = (uint8_t)my;
  s->make = (uint8_t)make;
  s->kind = (uint8_t)scene3dGroundKindOfTile(after);
  s->born = es->clock;
  s->puffAt = es->clock;
  y = fxHeightAt(es, heights, cx, cz);
  if (fxIsBoarded(make)) {
    float low, top;
    fxBoardedSpan(es, heights, s, &low, &top);
    /* Dust kicked up round the foot as the boards go up. */
    for (i = 0; i < 4; i++) {
      float ox = (i & 1) ? 0.45f : -0.45f, oz = (i & 2) ? 0.45f : -0.45f;
      fxAddPuff(es, cx + ox, low + 0.12f, cz + oz, 0.25f, 0.35f, 0.9f,
                es->colours.kDust);
    }
  } else if (make == FX_MAKE_MINE) {
    /* Soil thrown up as he digs it in. */
    FxSpot *d = fxSpot(es, es->debris, FX_DEBRIS, cx, y + 0.02f, cz);
    memcpy(d->rgba, es->colours.kEarth, 4);
    d->heading = fxRandom(es) * TWO_PI_F;
    d->scale = 0.45f;
    fxGroundPuffs(es, cx, y, cz, scene3dGroundKindOfTile(after), 2, 0.10f);
  } else if (make == FX_MAKE_BOAT || make == FX_MAKE_BRIDGE) {
    fxSpot(es, es->ripple, FX_RIPPLES, cx,
           y + fxWaterLevelAt(es, om, cx, cz), cz);
    fxAddPuff(es, cx, y + 0.05f, cz, 0.20f, 0.40f, 0.6f, es->colours.kWake);
  } else {
    for (i = 0; i < 3; i++) {
      fxAddPuff(es, cx + (fxRandom(es) - 0.5f) * 0.6f, y + 0.06f,
                cz + (fxRandom(es) - 0.5f) * 0.6f, 0.18f, 0.35f, 0.8f,
                make == FX_MAKE_ROAD ? es->colours.kGrit : es->colours.kDust);
    }
    if (make == FX_MAKE_ROAD && fxRoadSettleOn(es)) {
      /* The new surface dark, and grit rolling out low from its edges. */
      fxFreshRoadMark(es, heights, mx, my);
      for (i = 0; i < 6; i++) {
        float turn = (float)i * (TWO_PI_F / 6.0f) + fxRandom(es) * 0.4f;
        FxPuff *f = fxAddPuff(es, cx + sinf(turn) * 0.42f, y + 0.05f,
                              cz - cosf(turn) * 0.42f, 0.06f, 0.10f, 1.1f,
                              es->colours.kGrit);
        f->scale = 1.5f;
        f->drift[0] += sinf(turn) * 0.32f;
        f->drift[2] -= cosf(turn) * 0.32f;
      }
    }
  }
}

/* The boards come off a finished wall or pillbox: dust off its top and a
 * few bits of timber. */
static void fxFinishSite(Scene3dEntityState *es, const uint8_t *heights,
                         FxSite *s) {
  if (fxIsBoarded(s->make)) {
    float cx = (float)s->mx + 0.5f, cz = (float)s->my + 0.5f;
    float low, top;
    int i;
    fxBoardedSpan(es, heights, s, &low, &top);
    for (i = 0; i < (fxFewEffects(es) ? 2 : 4); i++) {
      float turn = (float)i * (TWO_PI_F / 4.0f) + 0.6f;
      fxAddPuff(es, cx + sinf(turn) * 0.38f, top + 0.05f,
                cz - cosf(turn) * 0.38f, 0.30f, 0.30f, 0.8f, es->colours.kDust);
    }
    {
      FxSpot *d = fxSpot(es, es->debris, FX_DEBRIS, cx, top, cz);
      memcpy(d->rgba, es->colours.kTimber, 4);
      d->heading = fxRandom(es) * TWO_PI_F;
      d->scale = 0.7f;
    }
  }
  s->used = false;
}

/* Ends the work on every square that has been made into something else
 * again, has no builder near it any more, or is done. A square changed again
 * leaves nothing: whatever changed it shows for itself. feet holds where the
 * builders on foot are, in x and z. */
static void fxCheckSites(Scene3dEntityState *es, const OverviewMap *om,
                         const uint8_t *heights, const float (*feet)[2],
                         int feetCount) {
  int i, k;
  for (i = 0; i < FX_SITES; i++) {
    FxSite *s = &es->site[i];
    float cx = (float)s->mx + 0.5f, cz = (float)s->my + 0.5f;
    bool beside = false;
    if (!s->used) continue;
    if (om == NULL ||
        (uint8_t)scene3dGroundKindOfTile(om->tile[s->mx][s->my]) != s->kind) {
      s->used = false;
      continue;
    }
    for (k = 0; k < feetCount && !beside; k++) {
      float dx = feet[k][0] - cx, dz = feet[k][1] - cz;
      beside = dx * dx + dz * dz <= FX_SITE_NEAR * FX_SITE_NEAR;
    }
    if (!beside || es->clock - s->born >= fxSiteLife(s)) {
      fxFinishSite(es, heights, s);
    }
  }
}

/* A builder at work on a site: up and down with his hammer, and at each blow
 * sparks off it, or chips of wood off a tree, or grit off a road. He works
 * on the ground, inside the boarding of a wall or a pillbox. */
static void fxAtWork(Scene3dEntityState *es, Scene3dPlacement *p,
                     FxSite *s) {
  float swing = (es->clock - s->born) * FX_HAMMER_RATE;
  float due = floorf(swing + 0.5f);
  float ahead = 0.12f;

  p->param = (uint8_t)(swing - floorf(swing) < 0.5f ? SCENE3D_BUILDER_WORK_A
                                                    : SCENE3D_BUILDER_WORK_B);
  if (due <= s->blow) return;
  s->blow = due;
  {
    float x = p->pos[0] + sinf(p->heading) * ahead;
    float z = p->pos[2] - cosf(p->heading) * ahead;
    float y = p->pos[1] + 0.04f;
    if (s->make == FX_MAKE_FARM || s->make == FX_MAKE_ROAD ||
        s->make == FX_MAKE_BOAT || s->make == FX_MAKE_BRIDGE ||
        s->make == FX_MAKE_MINE) {
      FxSpot *d = fxSpot(es, es->debris, FX_DEBRIS, x, y, z);
      memcpy(d->rgba, s->make == FX_MAKE_ROAD   ? es->colours.kGrit
                      : s->make == FX_MAKE_FARM ? es->colours.kChips
                      : s->make == FX_MAKE_MINE ? es->colours.kEarth
                                                : es->colours.kTimber, 4);
      d->heading = fxRandom(es) * TWO_PI_F;
      d->scale = 0.35f;
    } else {
      FxSpot *k = fxSpot(es, es->spark, FX_SPARKS, x, y, z);
      k->heading = fxRandom(es) * TWO_PI_F;
    }
  }
}

static Scene3dPlacement *fxPlace(Scene3dPlacement *out, int maxOut, int *count,
                                 Scene3dPlacement *spare, uint8_t kind,
                                 int param, const uint8_t rgba[4]) {
  Scene3dPlacement *p = nextSlot(out, maxOut, *count, spare);
  (*count)++;
  p->kind = kind;
  p->param = (uint8_t)param;
  p->flags = SCENE3D_ENT_EFFECT;
  setColour(p, rgba);
  return p;
}

static int puffStage(float part) {
  int stage = (int)(part * (float)SCENE3D_PUFF_STAGES);
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_PUFF_STAGES) stage = SCENE3D_PUFF_STAGES - 1;
  return stage;
}

/* The boarding round a wall or a pillbox being built, from its top down to
 * where the work has reached: whole at first, and then a course at a time
 * off its foot, as if what it hides were going up inside it, with dust where
 * the boards come away. The builder works inside it, on the ground. */
static void fxDrawSite(Scene3dEntityState *es, FxSite *s,
                       Scene3dPlacement *out, int maxOut, int *count,
                       Scene3dPlacement *spare, const uint8_t *heights) {
  const float course = SCENE3D_SCAFFOLD_COURSE;
  float cx = (float)s->mx + 0.5f, cz = (float)s->my + 0.5f;
  float low, top, done, reached;
  int lesser, courses, k;
  Scene3dPlacement *p;

  if (!s->used || !fxIsBoarded(s->make)) return;
  lesser = s->make == FX_MAKE_PILL ? SCENE3D_SCAFFOLD_SMALL : 0;
  fxBoardedSpan(es, heights, s, &low, &top);
  done = fxClamp01((es->clock - s->born - FX_RAISE_WAIT) /
                   (FX_RAISE_TIME - FX_RAISE_WAIT));
  reached = low + (top - low) * done;
  courses = (int)ceilf((top - reached) / course - 0.001f);
  for (k = 0; k < courses; k++) {
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_SCAFFOLD,
                lesser | ((k & 1) ? SCENE3D_SCAFFOLD_SHADE : 0),
                kScene3dColourPlain);
    p->pos[0] = cx;
    p->pos[1] = top - (float)(k + 1) * course;
    p->pos[2] = cz;
  }
  p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_SCAFFOLD,
              lesser | SCENE3D_SCAFFOLD_TOP, kScene3dColourPlain);
  p->pos[0] = cx;
  p->pos[1] = top;
  p->pos[2] = cz;
  /* Dust off the boards as they come away, now and then. */
  if (done > 0.0f && done < 1.0f && !fxFewEffects(es) &&
      es->clock - s->puffAt >= 0.11f) {
    float along = (fxRandom(es) - 0.5f) * 0.9f;
    float side = lesser ? SCENE3D_SCAFFOLD_SMALL_HALF : SCENE3D_SCAFFOLD_HALF;
    int face = (int)(fxRandom(es) * 4.0f) & 3;
    float x = cx + (face == 0 ? side : face == 1 ? -side : along);
    float z = cz + (face == 2 ? side : face == 3 ? -side : along);
    FxPuff *f = fxAddPuff(es, x, reached + 0.04f, z, 0.20f, 0.30f, 0.7f,
                          es->colours.kDust);
    f->scale = 0.7f;
    s->puffAt = es->clock;
  }
}

static void fxSmokeColumn(Scene3dEntityState *es, const float base[3],
                          float age, float stop, bool always, float tall,
                          float width, int billows, uint32_t seed,
                          const uint8_t rgba[4], Scene3dPlacement *out,
                          int maxOut, int *count, Scene3dPlacement *spare);

/* A wreck burning at ultra quality: four tongues of fire of different sizes,
 * each flickering in its own time, embers rising off it, and a tall column
 * of thick black smoke (fxSmokeColumn) leaning the way the wind blows, which
 * goes on rising for FX_COLUMN_LIFE after the fire is out. */
static void fxUltraWreckFire(Scene3dEntityState *es, FxSpot *w, int which,
                             float age, float dt, Scene3dPlacement *out,
                             int maxOut, int *count, Scene3dPlacement *spare) {
  static const float kTurn[4] = { 0.6f, 3.6f, 2.1f, 5.0f };
  static const float kOut[4] = { 0.13f, 0.14f, 0.21f, 0.04f };
  static const float kSize[4] = { 1.0f, 0.85f, 0.6f, 0.75f };
  Scene3dPlacement *p;
  int k;
  if (age < FX_WRECK_LIFE - 1.6f) {
    float fade = age < 3.5f ? 1.0f : 1.0f - 0.5f * (age - 3.5f) / 2.0f;
    for (k = 0; k < 4; k++) {
      float turn = w->heading + kTurn[k];
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_FLAME,
                  SCENE3D_FLAME_FULL +
                      ((int)(es->clock * 11.0f) + k * 2 + which) %
                          SCENE3D_FLAME_STAGES,
                  kScene3dColourPlain);
      p->pos[0] = w->pos[0] + sinf(turn) * kOut[k];
      p->pos[1] = w->pos[1] + (k == 3 ? 0.22f : 0.16f);
      p->pos[2] = w->pos[2] - cosf(turn) * kOut[k];
      p->heading = turn * 2.0f;
      p->scale = kSize[k] * fade;
    }
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_SPARKS,
                SCENE3D_EMBERS + ((int)(es->clock * 9.0f) + which) %
                                     SCENE3D_EMBER_PHASES,
                kScene3dColourPlain);
    memcpy(p->pos, w->pos, sizeof(p->pos));
    p->pos[1] += 0.20f;
    p->heading = w->heading;
  }
  {
    float base[3];
    base[0] = w->pos[0];
    base[1] = w->pos[1] + 0.30f;
    base[2] = w->pos[2];
    fxSmokeColumn(es, base, age, FX_WRECK_LIFE - 1.0f, false, FX_WRECK_TALL,
                  1.0f, FX_WRECK_BILLOWS,
                  fxHash((uint32_t)(w->pos[0] * 64.0f),
                         (uint32_t)(w->pos[2] * 64.0f), (uint32_t)which),
                  es->colours.kBlastSoot, out, maxOut, count, spare);
  }
  (void)dt;
}

/* A badly damaged tank at ultra quality: a small fire on its engine deck
 * with embers rising off it, under the smoke it already trails. pos is the
 * tank's place, up on a boat's deck where it is on one. */
static void fxUltraHurtFire(Scene3dEntityState *es, const float pos[3],
                            float heading, uint8_t player, int which,
                            Scene3dPlacement *out, int maxOut, int *count,
                            Scene3dPlacement *spare) {
  const Scene3dFixedPoints *pts = fxPoints(es);
  float fx = sinf(heading), fz = -cosf(heading);
  Scene3dPlacement *p;
  if (es->hurtSmokeOff || fxHurtShare(es, player) < FX_HURT_BLACK) return;
  p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_FLAME,
              SCENE3D_FLAME_FULL + ((int)(es->clock * 12.0f) + which * 3) %
                                       SCENE3D_FLAME_STAGES,
              kScene3dColourPlain);
  p->pos[0] = pos[0] - fx * pts->smokeZ;
  p->pos[1] = pos[1] + pts->smokeHeight - 0.04f;
  p->pos[2] = pos[2] - fz * pts->smokeZ;
  p->heading = heading;
  p->scale = 0.42f;
  p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_SPARKS,
              SCENE3D_EMBERS + ((int)(es->clock * 9.0f) + which) %
                                   SCENE3D_EMBER_PHASES,
              kScene3dColourPlain);
  p->pos[0] = pos[0] - fx * pts->smokeZ;
  p->pos[1] = pos[1] + pts->smokeHeight;
  p->pos[2] = pos[2] - fz * pts->smokeZ;
  p->heading = heading;
  p->scale = 0.6f;
}

/* An explosion first seen at ultra quality, on land, with the built-in
 * explosion: it burns on (FxBurn). On a mine's square, or on or beside a
 * pillbox with no armour left as it goes off, it is a big one; a tank's
 * fireball and its trail burn as a shell's does, in a big blast's smoke. */
static void fxBurnFromBang(Scene3dEntityState *es, float x, float ground,
                           float z, int stage, bool fireball,
                           const OverviewMap *om) {
  int mx = (int)x, my = (int)z, k;
  bool big = false;
  if (om != NULL && !offMap(mx, my) &&
      (om->flags[mx][my] & OVERVIEW_F_MINE) != 0) {
    big = true;
  }
  for (k = 0; k < 5 && !big && om != NULL && stage <= FX_BANG_NEW; k++) {
    float dx = k == 0 ? 0.0f : (k & 1) ? 0.45f : -0.45f;
    float dz = k == 0 ? 0.0f : (k & 2) ? 0.45f : -0.45f;
    int px = (int)(x + dx), py = (int)(z + dz), armour = 15;
    if (!offMap(px, py) && scene3dGroundPillOfTile(om->tile[px][py], &armour,
                                                   NULL) &&
        armour == 0) {
      big = true;
    }
  }
  fxStartBurn(es, x, ground, z, big, big, (float)stage * 0.05f,
              big || fireball ? es->colours.kBurnSmoke
                              : es->colours.kBlastSmoke);
}

/* One billow of a burning blast as it is now: where it is, how big, which
 * way it is turned and its param, or false where it is not drawn, not yet
 * out of the fire or gone. Each rises on its own path, quickly at first and
 * slowing, rolling outward as it nears its height, and once up drifts the
 * way the wind blows; a big blast's lower billows make its column and its
 * upper ones the cap, which spreads wider and cools first. */
static bool fxBurnBillow(const FxBurn *b, int k, float at[3], float *scale,
                         float *heading, int *param, float *opacity) {
  uint32_t h1 = fxHash(b->seed, (uint32_t)k, 911u);
  uint32_t h2 = fxHash(b->seed, (uint32_t)k, 3307u);
  float delay, tall, tau, reach, size, born, fire, smoke, drift, grow;
  float a, risen, turn, out, blown;
  int stage;
  if (b->big) {
    bool cap = k >= 5;
    delay = 0.035f * (float)k * (0.6f + 0.8f * fxHashUnit(h1, 0));
    if (cap) {
      tall = 2.9f + 1.5f * fxHashUnit(h1, 8);
      tau = 1.0f + 0.7f * fxHashUnit(h1, 16);
      reach = 0.75f + 0.75f * fxHashUnit(h1, 24);
      size = 0.88f + 0.34f * fxHashUnit(h2, 0);
      fire = FX_BIG_FIRE * (0.40f + 0.22f * fxHashUnit(h2, 8));
    } else {
      /* The column, the lowest burning longest. */
      tall = (0.75f + 0.45f * (float)k) * (0.85f + 0.3f * fxHashUnit(h1, 8));
      tau = 0.6f + 0.5f * fxHashUnit(h1, 16);
      reach = 0.15f + 0.40f * fxHashUnit(h1, 24);
      size = 0.62f + 0.22f * fxHashUnit(h2, 0);
      fire = FX_BIG_FIRE * (0.94f - 0.09f * (float)k) *
             (0.85f + 0.15f * fxHashUnit(h2, 8));
    }
    born = 0.30f;
    smoke = FX_BIG_SMOKE * (0.7f + 0.3f * fxHashUnit(h2, 16));
    drift = 0.26f;
    grow = 0.045f;
  } else {
    delay = 0.06f * (float)k * (0.5f + fxHashUnit(h1, 0));
    tall = (0.60f + 0.30f * (float)k) * (0.85f + 0.3f * fxHashUnit(h1, 8));
    tau = 0.40f + 0.35f * fxHashUnit(h1, 16);
    reach = 0.10f + 0.25f * fxHashUnit(h1, 24);
    size = 0.36f + 0.12f * fxHashUnit(h2, 0);
    born = 0.16f;
    fire = FX_SHELL_FIRE * (0.65f + 0.35f * fxHashUnit(h2, 8)) *
           (1.0f - 0.12f * (float)k);
    smoke = FX_SHELL_SMOKE * (0.7f + 0.3f * fxHashUnit(h2, 16));
    drift = 0.22f;
    grow = 0.035f;
  }
  a = b->age - delay;
  if (a < 0.0f || a >= fire + smoke) return false;
  risen = 1.0f - expf(-a / tau);
  turn = fxHashUnit(h2, 24) * TWO_PI_F;
  out = reach * (0.35f + 0.65f * risen);
  blown = a > tau ? (a - tau) * drift : 0.0f;
  at[0] = b->pos[0] + cosf(turn) * out + FX_WIND_X * blown;
  at[1] = b->pos[1] + 0.22f + tall * risen + 0.08f * a;
  at[2] = b->pos[2] + sinf(turn) * out + FX_WIND_Z * blown;
  *scale = born + (size - born) * risen + grow * a;
  *heading = turn * 3.0f;
  if (a < fire) {
    /* White-hot only for a moment, longer orange and red; see-through and
       smaller once the blast is drawn thin. */
    stage = (int)(powf(a / fire, 0.65f) * (float)SCENE3D_FIRE_STAGES);
    if (stage >= SCENE3D_FIRE_STAGES) stage = SCENE3D_FIRE_STAGES - 1;
    *param = (b->thin ? SCENE3D_PUFF_FIRE_THIN : SCENE3D_PUFF_FIRE) + stage;
    if (b->thin) *scale *= FX_NEAR_FIRE_SIZE;
    if (opacity != NULL) {
      *opacity = b->thin ? SCENE3D_FIRE_THIN_ALPHA : 0.9f;
    }
  } else {
    /* The nearer the player, the thinner the smoke starts. */
    int from = SCENE3D_BILLOW_AFTER_FIRE +
               (b->nearness > 0.0f ? (int)(b->nearness * FX_NEAR_SMOKE + 0.5f) : 0);
    stage = from + (int)((a - fire) / smoke *
                         (float)(SCENE3D_BILLOW_STAGES - from));
    if (stage >= SCENE3D_BILLOW_STAGES) stage = SCENE3D_BILLOW_STAGES - 1;
    *param = SCENE3D_PUFF_BILLOW + stage;
    if (opacity != NULL) {
      float left = 1.0f - (float)stage / (float)(SCENE3D_BILLOW_STAGES - 1);
      *opacity = 0.9f * powf(left, 1.3f);
    }
  }
  return true;
}

/* How near a burning blast is to the player's own tank and to the camera
 * that follows it, which is FX_CAMERA_BACK behind it: 1 within FX_NEAR_FULL
 * of the line between them, 0 at FX_NEAR_FROM or further, and 0 while the
 * player's tank is not in the build (it has been blown up). */
static float fxBurnNearness(const Scene3dEntityState *es, const FxBurn *b) {
  float fx, fz, cx, cz, lx, lz, along, dx, dz, d;
  if (!es->selfSeen) return 0.0f;
  fx = sinf(es->selfHeading);
  fz = -cosf(es->selfHeading);
  cx = es->selfPos[0] - fx * FX_CAMERA_BACK;
  cz = es->selfPos[2] - fz * FX_CAMERA_BACK;
  lx = es->selfPos[0] - cx;
  lz = es->selfPos[2] - cz;
  along = ((b->pos[0] - cx) * lx + (b->pos[2] - cz) * lz) / (lx * lx + lz * lz);
  along = fxClamp01(along);
  dx = b->pos[0] - (cx + lx * along);
  dz = b->pos[2] - (cz + lz * along);
  d = sqrtf(dx * dx + dz * dz);
  return fxClamp01((FX_NEAR_FROM - d) / (FX_NEAR_FROM - FX_NEAR_FULL));
}

/* How much of the chase camera's picture a burning blast's billows cover as
 * they are now, as a share of it, each weighted by how thick it is: from
 * where each is and how big, seen from where the chase camera stands behind
 * the player's tank. */
static float fxBurnScreen(const Scene3dEntityState *es, const FxBurn *b) {
  float fx = sinf(es->selfHeading), fz = -cosf(es->selfHeading);
  float eye[3], look[3], len, share = 0.0f;
  int k, c;
  if (!es->selfSeen) return 0.0f;
  eye[0] = es->selfPos[0] - fx * FX_CAMERA_BACK;
  eye[1] = es->selfPos[1] + FX_CAMERA_UP;
  eye[2] = es->selfPos[2] - fz * FX_CAMERA_BACK;
  look[0] = es->selfPos[0] + fx * FX_CAMERA_AHEAD - eye[0];
  look[1] = es->selfPos[1] - eye[1];
  look[2] = es->selfPos[2] + fz * FX_CAMERA_AHEAD - eye[2];
  len = sqrtf(look[0] * look[0] + look[1] * look[1] + look[2] * look[2]);
  for (c = 0; c < 3; c++) look[c] /= len;
  for (k = 0; k < (b->big ? FX_BIG_BILLOWS : FX_SHELL_BILLOWS); k++) {
    float at[3], scale, heading, opacity, v[3], dist, depth, spread;
    int param;
    if (!fxBurnBillow(b, k, at, &scale, &heading, &param, &opacity)) continue;
    for (c = 0; c < 3; c++) v[c] = at[c] - eye[c];
    dist = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    depth = v[0] * look[0] + v[1] * look[1] + v[2] * look[2];
    /* Out of the picture, or behind the eye. */
    if (dist < 1e-3f || depth < 0.55f * dist) continue;
    spread = 0.9f * scale / (depth > 0.3f ? depth : 0.3f);
    spread = 3.14159f * spread * spread / FX_CAMERA_SPAN;
    share += opacity * (spread < 1.0f ? spread : 1.0f);
  }
  return share;
}

/* How much a burning blast hides round the player's tank: a big one at its
 * thickest 4, a shell's 1, less as its smoke thins and as it is further
 * off, half as much once hurried, and nothing past FX_COVER_NEAR. */
static float fxBurnCover(const Scene3dEntityState *es, const FxBurn *b) {
  float fire = fxBurnFire(b), cover, dx, dz, d;
  if (!es->selfSeen) return 0.0f;
  dx = b->pos[0] - es->selfPos[0];
  dz = b->pos[2] - es->selfPos[2];
  d = sqrtf(dx * dx + dz * dz);
  if (d >= FX_COVER_NEAR) return 0.0f;
  cover = b->age < fire
              ? 1.0f
              : powf(fxClamp01(1.0f - (b->age - fire) /
                                          (fxBurnLife(b) - fire)),
                     1.3f);
  cover *= (b->big ? 4.0f : 1.0f) * (1.0f - 0.6f * d / FX_COVER_NEAR);
  return b->speed > 1.0f ? cover * 0.5f : cover;
}

/* Ages the blasts burning at ultra quality, keeps them from hiding a fight
 * (FX_BURNS) and places what each is now: its billows, its heart while it is
 * hot, and a big one's streamers. */
static void fxDrawBurns(Scene3dEntityState *es, float dt, Scene3dPlacement *out,
                        int maxOut, int *count, Scene3dPlacement *spare) {
  float cover = 0.0f, screen = 0.0f;
  int i, k, live = 0, bigLive = 0;
  for (i = 0; i < FX_BURNS; i++) {
    FxBurn *b = &es->burn[i];
    float nearNow, quick = 1.0f;
    if (!b->used) continue;
    /* Near the player's tank, once its first FX_NEAR_PUNCH seconds are
       over, it burns out and its smoke thins quickly, its fire see-through:
       the fire done in about FX_NEAR_GONE seconds at the nearest. */
    nearNow = fxBurnNearness(es, b);
    if (b->nearness < 0.0f) {
      b->nearness = nearNow;
    } else {
      b->nearness += (nearNow - b->nearness) * (1.0f - expf(-FX_NEAR_EASE * dt));
    }
    /* Judged on the age it had before this build moves it on, so a build
       that moves no time on (the game paused) judges nothing: it would make
       the next step's change while the world stands still. */
    if (dt > 0.0f && b->age >= FX_NEAR_PUNCH) {
      float most = (fxBurnFire(b) - FX_NEAR_PUNCH) /
                   (FX_NEAR_GONE - FX_NEAR_PUNCH);
      if (most > 1.0f) quick = 1.0f + b->nearness * (most - 1.0f);
      if (b->nearness >= 0.5f) b->thin = true;
    }
    b->age += dt * b->speed * quick;
    if (b->age >= fxBurnLife(b) || es->skinBursts) {
      b->used = false;
      continue;
    }
    if (b->speed <= 1.0f) {
      live++;
      if (b->big) bigLive++;
    }
    cover += fxBurnCover(es, b);
  }
  /* Too many burning at their own pace, too many of them big, or too much
     smoke round the player's tank: the readiest to go is hurried along,
     again until none is too many. */
  while (live > FX_BURNS_LIVE || bigLive > FX_BIG_LIVE ||
         cover > FX_COVER_MOST) {
    bool forBig = live <= FX_BURNS_LIVE && bigLive > FX_BIG_LIVE;
    bool forCover = live <= FX_BURNS_LIVE && bigLive <= FX_BIG_LIVE;
    FxBurn *pick = NULL;
    float readiest = -1.0f;
    for (i = 0; i < FX_BURNS; i++) {
      FxBurn *b = &es->burn[i];
      float spent;
      if (!b->used || b->speed > 1.0f || (forBig && !b->big) ||
          (forCover && fxBurnCover(es, b) <= 0.0f)) {
        continue;
      }
      spent = fxBurnSpent(es, b);
      if (spent > readiest) {
        readiest = spent;
        pick = b;
      }
    }
    if (pick == NULL) break;
    cover -= fxBurnCover(es, pick) * 0.5f;
    pick->speed = FX_HURRY;
    live--;
    if (pick->big) bigLive--;
  }

  /* Never more than FX_SCREEN_MOST of the chase camera's picture covered:
     past that, the blast covering most of it, which is the nearest and
     biggest, is drawn as if right by the player's tank, see-through and
     burning out quickly, and so on until the rest fit. One in its first
     FX_NEAR_PUNCH seconds is left its punch. */
  for (i = 0; i < FX_BURNS && es->selfSeen; i++) {
    if (es->burn[i].used) screen += fxBurnScreen(es, &es->burn[i]);
  }
  while (screen > FX_SCREEN_MOST) {
    FxBurn *pick = NULL;
    float most = 0.0f;
    for (i = 0; i < FX_BURNS; i++) {
      FxBurn *b = &es->burn[i];
      float share;
      if (!b->used || b->age < FX_NEAR_PUNCH ||
          (b->thin && b->nearness >= 0.99f)) {
        continue;
      }
      share = fxBurnScreen(es, b);
      if (share > most) {
        most = share;
        pick = b;
      }
    }
    if (pick == NULL) break;
    pick->thin = true;
    pick->nearness = 1.0f;
    screen -= most - fxBurnScreen(es, pick);
  }

  for (i = 0; i < FX_BURNS; i++) {
    FxBurn *b = &es->burn[i];
    Scene3dPlacement *p;
    float fire, from, to;
    if (!b->used) continue;
    for (k = 0; k < (b->big ? FX_BIG_BILLOWS : FX_SHELL_BILLOWS); k++) {
      float at[3], scale, heading;
      int param;
      if (!fxBurnBillow(b, k, at, &scale, &heading, &param, NULL)) continue;
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_PUFF, param,
                  b->smoke);
      memcpy(p->pos, at, sizeof(p->pos));
      p->heading = heading;
      p->scale = scale;
    }
    /* The heart, which gives the blast's light as it cools: its stage, and
       so its light, steps between two as the clock flickers, more often the
       later, so that the light fades evenly. */
    fire = fxBurnFire(b);
    from = b->big ? 0.35f : 0.30f;
    to = fire * (b->big ? 0.92f : 0.80f);
    if (b->age >= from && b->age < to) {
      float part = (b->age - from) / (to - from);
      float stageAt = b->big ? 3.0f + 4.0f * part : 5.0f + 2.0f * part;
      int stage = (int)stageAt;
      uint32_t flick = fxHash((uint32_t)(es->clock * 15.0f), b->seed, 5u);
      if (stage < SCENE3D_EXPLOSION_STAGES - 1 &&
          fxHashUnit(flick, 8) < stageAt - (float)stage) {
        stage++;
      }
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_EXPLOSION,
                  SCENE3D_BLAST_HEART + stage, kScene3dColourPlain);
      memcpy(p->pos, b->pos, sizeof(p->pos));
      p->pos[1] += b->big ? 0.45f + 0.8f * (1.0f - expf(-b->age / 1.1f))
                          : 0.32f + 0.45f * (1.0f - expf(-b->age / 0.5f));
      p->heading = fxHashUnit(b->seed, 16) * TWO_PI_F;
      p->scale = (b->big ? 1.5f : 0.55f) * (b->thin ? 0.6f : 1.0f);
    }
    if (b->streamers &&
        b->age < (float)SCENE3D_STREAMER_STAGES * SCENE3D_STREAMER_STEP) {
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_DEBRIS,
                  SCENE3D_STREAMERS + (int)(b->age / SCENE3D_STREAMER_STEP),
                  kScene3dColourPlain);
      memcpy(p->pos, b->pos, sizeof(p->pos));
      p->pos[1] -= SCENE3D_STREAMER_GROUND;
      p->heading = fxHashUnit(b->seed, 24) * TWO_PI_F;
    }
  }
}

/* A column of smoke rising from `base` at ultra quality, `age` seconds after
 * it started: a billow leaves the fire every FX_COLUMN_LIFE / billows
 * seconds and climbs to `tall` over FX_COLUMN_LIFE, quickly at first, dark
 * and thick at the foot, widening to `width` times its own size and paling
 * as it climbs, leaning more and more the way the wind blows and breaking
 * into drifting puffs at the top. Billows leave until `stop` seconds; with
 * `always` the column has been rising for ever and never stops. Each billow
 * is worked out from its age and a hash of `seed`, so nothing is kept. */
static void fxSmokeColumn(Scene3dEntityState *es, const float base[3],
                          float age, float stop, bool always, float tall,
                          float width, int billows, uint32_t seed,
                          const uint8_t rgba[4], Scene3dPlacement *out,
                          int maxOut, int *count, Scene3dPlacement *spare) {
  const float slow = 5.0f;
  float every = FX_COLUMN_LIFE / (float)billows;
  float top = 1.0f - expf(-FX_COLUMN_LIFE / slow);
  float leanBy = 0.5f + 0.5f * tall / FX_WRECK_TALL;
  int first = (int)floorf((age - FX_COLUMN_LIFE) / every) + 1;
  int last = (int)floorf(age / every);
  int j;
  if (!always && first < 0) first = 0;
  for (j = first; j <= last; j++) {
    Scene3dPlacement *p;
    float b = age - (float)j * every, part, rise, lean, size;
    uint32_t h;
    int stage;
    if (b < 0.0f || b >= FX_COLUMN_LIFE) continue;
    if (!always && (float)j * every > stop) continue;
    part = b / FX_COLUMN_LIFE;
    h = fxHash(seed, (uint32_t)j, 1213u);
    rise = tall * (1.0f - expf(-b / slow)) / top;
    lean = (0.22f * b + 0.028f * b * b) * leanBy;
    size = width * (0.22f + 0.28f * fxClamp01(b / 0.5f) +
                    1.25f * powf(part, 0.6f));
    stage = (int)(part * (float)SCENE3D_BILLOW_STAGES);
    if (stage >= SCENE3D_BILLOW_STAGES) stage = SCENE3D_BILLOW_STAGES - 1;
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_PUFF,
                SCENE3D_PUFF_BILLOW + stage, rgba);
    p->pos[0] = base[0] + FX_WIND_X * lean +
                (fxHashUnit(h, 0) - 0.5f) * width *
                    (0.25f + 1.6f * part * part);
    p->pos[1] = base[1] + rise + (fxHashUnit(h, 8) - 0.5f) * width * part;
    p->pos[2] = base[2] + FX_WIND_Z * lean +
                (fxHashUnit(h, 16) - 0.5f) * width *
                    (0.25f + 1.6f * part * part);
    p->heading = fxHashUnit(h, 24) * TWO_PI_F;
    p->scale = size * (0.85f + 0.3f * fxHashUnit(h, 4));
  }
  (void)es;
}

/* A gun going off at ultra quality, beside its flash p, which is at the
 * muzzle facing the way the gun does: the flash tipped with the barrel, a
 * flash on the ground under it while it is bright and, the moment it fires,
 * dust kicked off the ground and pale smoke rolled forward out of the muzzle
 * and to both sides, slowing and left hanging for two or three seconds.
 * own is the player's own gun, whose smoke is cleared from where the player
 * aims as the own tank's damage smoke is. */
static void fxUltraGun(Scene3dEntityState *es, Scene3dPlacement *p,
                       float pitch, int stage, bool fired, bool own,
                       const OverviewMap *om, const uint8_t *heights,
                       Scene3dPlacement *out, int maxOut, int *count,
                       Scene3dPlacement *spare) {
  float muzzle[3], heading = p->heading;
  float fx = sinf(heading), fz = -cosf(heading);
  float gx, gz, ground;
  Scene3dGroundKind kind;
  int k;
  memcpy(muzzle, p->pos, sizeof(muzzle));
  p->pitch = pitch;
  gx = muzzle[0] + fx * 0.30f;
  gz = muzzle[2] + fz * 0.30f;
  ground = fxHeightAt(es, heights, gx, gz);
  kind = kindAt(om, gx, gz);
  if (stage < SCENE3D_FLASH_GROUND_STAGES && !isWaterKind(kind) &&
      muzzle[1] - ground < 0.8f) {
    Scene3dPlacement *g = fxPlace(out, maxOut, count, spare,
                                  SCENE3D_MODEL_MUZZLE_FLASH,
                                  SCENE3D_FLASH_GROUND + stage,
                                  kScene3dColourPlain);
    g->pos[0] = gx;
    g->pos[1] = ground;
    g->pos[2] = gz;
    g->heading = heading;
  }
  if (!fired) return;
  for (k = 0; k < FX_GUN_BILLOWS; k++) {
    float side = (k & 1) ? 1.0f : -1.0f;
    float along = 0.08f + 0.15f * (float)k;
    float aside = side * (0.03f + 0.03f * (float)k);
    float speed = 2.4f - 0.28f * (float)k + 0.4f * fxRandom(es);
    float spread = side * (0.35f + 0.9f * fxRandom(es)) *
                   (k < 2 ? 1.6f : 1.0f);
    FxPuff *f = fxAddPuff(es, muzzle[0] + fx * along - fz * aside,
                          muzzle[1] + 0.01f * (float)k,
                          muzzle[2] + fz * along + fx * aside, 0.12f, 0.10f,
                          FX_GUN_SMOKE_LIFE, es->colours.kGunSmoke);
    f->billow = true;
    f->ownGun = own;
    f->drift[0] += fx * speed - fz * spread;
    f->drift[2] += fz * speed + fx * spread;
    f->drag = 1.9f;
    f->scale = 0.16f + 0.035f * (float)k;
    f->grow = 3.2f;
    f->thin = 0.15f;
  }
  if (!isWaterKind(kind) && muzzle[1] - ground < 0.8f) {
    const uint8_t *dust = kind == SCENE3D_GROUND_ROAD ||
                                  kind == SCENE3D_GROUND_RUBBLE ||
                                  kind == SCENE3D_GROUND_CRATER ||
                                  kind == SCENE3D_GROUND_BASE ||
                                  kind == SCENE3D_GROUND_BRIDGE
                              ? es->colours.kRoadDust
                          : kind == SCENE3D_GROUND_SWAMP  ? es->colours.kMud
                          : kind == SCENE3D_GROUND_FOREST
                              ? es->colours.kFloorDust
                              : es->colours.kEarthDust;
    for (k = 0; k < 3; k++) {
      float side = (float)(k - 1) * 0.22f;
      FxPuff *d = fxAddDust(es, gx - fz * side, ground + 0.05f,
                            gz + fx * side, 0.30f, 0.50f, 1.4f, dust);
      d->drift[0] += fx * 0.5f - fz * side * 1.5f;
      d->drift[2] += fz * 0.5f + fx * side * 1.5f;
      d->scale = 1.5f;
      d->thin = 0.1f;
    }
  }
}

/* Tanks' blasts at ultra quality (FxBlast), stage by stage: on land the big
 * blast with metal thrown out of it and, once it is dying, black smoke; on
 * the water a great splash. */
static void fxDrawBlasts(Scene3dEntityState *es, Scene3dPlacement *out,
                         int maxOut, int *count, Scene3dPlacement *spare) {
  int i, k;
  for (i = 0; i < FX_BLASTS; i++) {
    FxBlast *b = &es->blast[i];
    Scene3dPlacement *p;
    int stage;
    if (!b->used) continue;
    stage = (int)((es->clock - b->born) / FX_BLAST_STEP);
    if (stage < 0) stage = 0;
    if (stage >= SCENE3D_EXPLOSION_STAGES) {
      b->used = false;
      continue;
    }
    if (b->water) {
      p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_SPLASH,
                  SCENE3D_SPLASH_BIG + stage, kScene3dColourPlain);
      memcpy(p->pos, b->pos, sizeof(p->pos));
      p->heading = fxHashUnit(b->seed, 0) * TWO_PI_F;
      continue;
    }
    /* The built-in blast's smoke is its burning on (FxBurn). */
    if (es->skinBursts && !b->smoked && stage >= 4) {
      b->smoked = true;
      for (k = 0; k < 5; k++) {
        FxPuff *f = fxAddPuff(es, b->pos[0] + 0.12f * (float)(k - 2),
                              b->pos[1] + 0.35f + 0.15f * (float)(k & 1),
                              b->pos[2] + 0.05f * (float)(k - 2),
                              0.70f + 0.1f * (float)(k & 1), 0.25f, 2.6f,
                              es->colours.kBlastSoot);
        f->scale = 1.1f + 0.08f * (float)k;
        f->drift[0] += FX_WIND_X * 0.3f;
        f->drift[2] += FX_WIND_Z * 0.3f;
      }
    }
    if (es->skinBursts) continue;
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_EXPLOSION,
                SCENE3D_BLAST_PARAM(SCENE3D_BLAST_BIG,
                                    (int)(b->seed % SCENE3D_BLAST_VARIANTS),
                                    stage),
                kScene3dColourPlain);
    memcpy(p->pos, b->pos, sizeof(p->pos));
    p->pos[1] += SCENE3D_EXPLOSION_HEIGHT * FX_BLAST_SCALE;
    p->heading = (fxHashUnit(b->seed, 8) - 0.5f) * 0.5f;
    p->scale = FX_BLAST_SCALE;
    p = fxPlace(out, maxOut, count, spare, SCENE3D_MODEL_DEBRIS,
                SCENE3D_THROWN_PARAM(SCENE3D_THROWN_BIG, stage),
                es->colours.kMetal);
    memcpy(p->pos, b->pos, sizeof(p->pos));
    p->pos[1] += SCENE3D_EXPLOSION_HEIGHT * 1.3f;
    p->heading = fxHashUnit(b->seed, 16) * TWO_PI_F;
    p->scale = 1.3f;
  }
}

/* What an explosion throws at ultra quality, kept until the effects are
 * placed. */
typedef struct FxThrow {
  float   pos[3];
  float   heading, scale;
  uint8_t param;
  uint8_t rgba[4];
} FxThrow;

/* What an explosion at (x, z) throws, by what it went off on or beside:
 * brick by a wall, concrete on a pillbox, earth or grit on the ground. */
static int fxThrownLook(const Scene3dEntityState *es, const OverviewMap *om,
                        float x, float z, uint8_t rgba[4]) {
  Scene3dGroundKind kind = kindAt(om, x, z);
  int k;
  if (kind == SCENE3D_GROUND_PILL) {
    memcpy(rgba, es->colours.kConcrete, 4);
    return SCENE3D_THROWN_HARD;
  }
  for (k = 0; k < 5; k++) {
    float dx = k == 0 ? 0.0f : (k & 1) ? 0.45f : -0.45f;
    float dz = k == 0 ? 0.0f : (k & 2) ? 0.45f : -0.45f;
    Scene3dGroundKind beside = kindAt(om, x + dx, z + dz);
    if (beside == SCENE3D_GROUND_BUILDING ||
        beside == SCENE3D_GROUND_HALF_BUILDING) {
      memcpy(rgba, es->colours.kBrick, 4);
      return SCENE3D_THROWN_HARD;
    }
  }
  /* Few colours, since a drawer keeps a model of each. */
  memcpy(rgba, kind == SCENE3D_GROUND_ROAD || kind == SCENE3D_GROUND_RUBBLE ||
                       kind == SCENE3D_GROUND_CRATER
                   ? es->colours.kGrit
                   : es->colours.kEarth,
         4);
  return SCENE3D_THROWN_SOFT;
}

/* An explosion placed at ultra quality: the fuller blast, or the fuller
 * splash on the water, laid out by a hash of where it is and when it was
 * first seen, and what it throws noted in throws. A skin's explosion is left
 * as it is. A tank's fireball, and one on a square where a mine was seen,
 * is a big one. */
static void fxUltraBang(Scene3dEntityState *es, Scene3dPlacement *p, float x,
                        float z, int stage, bool water, bool fireball,
                        float seenAt, const OverviewMap *om, FxThrow *throws,
                        int *throwCount) {
  uint32_t seed = fxHash((uint32_t)(x * 256.0f), (uint32_t)(z * 256.0f),
                         (uint32_t)(seenAt * 100.0f));
  int mx = (int)x, my = (int)z, form;
  bool mine, big;
  FxThrow *th;
  if (water) {
    p->param = (uint8_t)(SCENE3D_SPLASH_FULL + stage);
    p->heading = fxHashUnit(seed, 0) * TWO_PI_F;
    return;
  }
  if (es->skinBursts) return;
  mine = om != NULL && !offMap(mx, my) &&
         (om->flags[mx][my] & OVERVIEW_F_MINE) != 0;
  big = fireball || mine;
  p->param = (uint8_t)SCENE3D_BLAST_PARAM(
      big ? SCENE3D_BLAST_BIG : SCENE3D_BLAST_SHELL,
      (int)(seed % SCENE3D_BLAST_VARIANTS), stage);
  /* Leaning a little one way or the other, and a little bigger or smaller. */
  p->heading = (fxHashUnit(seed, 8) - 0.5f) * 0.6f;
  p->scale = (big ? 1.3f : 1.0f) + 0.25f * fxHashUnit(seed, 16);
  if (*throwCount >= FX_THROWS) return;
  th = &throws[(*throwCount)++];
  form = fxThrownLook(es, om, x, z, th->rgba);
  if (fireball) {
    form = SCENE3D_THROWN_BIG;
    memcpy(th->rgba, es->colours.kMetal, 4);
  }
  th->param = (uint8_t)SCENE3D_THROWN_PARAM(form, stage);
  th->pos[0] = x;
  th->pos[1] = p->pos[1];
  th->pos[2] = z;
  th->heading = fxHashUnit(seed, 24) * TWO_PI_F;
  th->scale = (big ? 1.25f : 1.0f) + 0.2f * fxHashUnit(seed, 4);
}

int scene3dBlastLightOfDetail(const Scene3dDetail *detail) {
  if (detail == NULL) return SCENE3D_BLAST_LIGHT_NONE;
  return detail->lighting                          ? SCENE3D_BLAST_LIGHT_FULL
         : detail->effects >= SCENE3D_EFFECTS_HIGH ? SCENE3D_BLAST_LIGHT_PLAIN
                                                   : SCENE3D_BLAST_LIGHT_NONE;
}

int scene3dBlastLightLevel(uint32_t quality) {
  Scene3dDetail detail;
  scene3dDetailOfQuality(quality, &detail);
  return scene3dBlastLightOfDetail(&detail);
}

int scene3dBlastLightsMost(int level) {
  return level == SCENE3D_BLAST_LIGHT_FULL    ? SCENE3D_BLAST_LIGHTS_FULL
         : level == SCENE3D_BLAST_LIGHT_PLAIN ? SCENE3D_BLAST_LIGHTS_PLAIN
                                              : 0;
}

/* The level the state's blasts light at (scene3dBlastLightOfDetail). */
static int fxBlastLight(const Scene3dEntityState *es) {
  return scene3dBlastLightOfDetail(fxDetail(es));
}

int scene3dBlastLightsPick(const Scene3dBlastLight *all, int count,
                           const float eye[3], const float (*planes)[4],
                           int most, int *picked) {
  float score[SCENE3D_BLAST_LIGHTS_MAX];
  int used = 0, i, c, side;
  if (all == NULL || picked == NULL || eye == NULL) return 0;
  if (count > SCENE3D_BLAST_LIGHTS_MAX) count = SCENE3D_BLAST_LIGHTS_MAX;
  for (i = 0; i < count; i++) {
    const Scene3dBlastLight *l = &all[i];
    float bright = l->rgb[0] > l->rgb[1] ? l->rgb[0] : l->rgb[1];
    float away = 0.0f;
    if (l->rgb[2] > bright) bright = l->rgb[2];
    for (c = 0; c < 3; c++) {
      float d = l->pos[c] - eye[c];
      away += d * d;
    }
    score[i] = bright / (1.0f + away / 100.0f);
    for (side = 0; planes != NULL && side < 6; side++) {
      const float *plane = planes[side];
      if (plane[0] * l->pos[0] + plane[1] * l->pos[1] + plane[2] * l->pos[2] +
              plane[3] < -l->reach) {
        score[i] = 0.0f;
      }
    }
  }
  while (used < most) {
    int best = -1;
    for (i = 0; i < count; i++) {
      if (score[i] > 0.0f && (best < 0 || score[i] > score[best])) best = i;
    }
    if (best < 0) break;
    picked[used++] = best;
    score[best] = 0.0f;
  }
  return used;
}

/* Adds a light, or joins it to one already within a little of it: the four
 * tongues of a wreck's fire are one light. With every slot taken it puts
 * out the dimmest, if that is dimmer than this one. */
static void fxAddLight(Scene3dEntityState *es, const float pos[3], float reach,
                       float r, float g, float b) {
  Scene3dBlastLight *l;
  float bright = r > g ? (r > b ? r : b) : (g > b ? g : b);
  int i, dimmest = -1;
  float least = bright;
  if (bright <= 0.01f) return;
  for (i = 0; i < es->lightCount; i++) {
    float dx, dy, dz, them, all;
    l = &es->light[i];
    dx = l->pos[0] - pos[0];
    dy = l->pos[1] - pos[1];
    dz = l->pos[2] - pos[2];
    if (dx * dx + dy * dy + dz * dz < 0.40f * 0.40f) {
      them = l->rgb[0] > l->rgb[1] ? l->rgb[0] : l->rgb[1];
      if (l->rgb[2] > them) them = l->rgb[2];
      all = them + bright;
      l->pos[0] = (l->pos[0] * them + pos[0] * bright) / all;
      l->pos[1] = (l->pos[1] * them + pos[1] * bright) / all;
      l->pos[2] = (l->pos[2] * them + pos[2] * bright) / all;
      l->rgb[0] += r;
      l->rgb[1] += g;
      l->rgb[2] += b;
      if (reach > l->reach) l->reach = reach;
      return;
    }
  }
  if (es->lightCount < SCENE3D_BLAST_LIGHTS_MAX) {
    l = &es->light[es->lightCount++];
  } else {
    for (i = 0; i < es->lightCount; i++) {
      const float *c = es->light[i].rgb;
      float them = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2])
                               : (c[1] > c[2] ? c[1] : c[2]);
      if (them < least) {
        least = them;
        dimmest = i;
      }
    }
    if (dimmest < 0) return;
    l = &es->light[dimmest];
  }
  memset(l, 0, sizeof(*l));
  memcpy(l->pos, pos, sizeof(l->pos));
  l->reach = reach;
  l->rgb[0] = r;
  l->rgb[1] = g;
  l->rgb[2] = b;
}

/* How many squares each way of a light its walls are looked for in. */
#define FX_WALL_GRID 16

/* Whether square (mx, my) is a building or a half building. */
static bool fxIsWall(const OverviewMap *om, int mx, int my) {
  Scene3dGroundKind kind;
  if (mx < 0 || my < 0 || mx >= MAP_ARRAY_SIZE || my >= MAP_ARRAY_SIZE) {
    return false;
  }
  kind = scene3dGroundKindOfTile(om->tile[mx][my]);
  return kind == SCENE3D_GROUND_BUILDING || kind == SCENE3D_GROUND_HALF_BUILDING;
}

/* How high the wall on square (mx, my) stands as a light's walls take it: a
 * half building's broken stumps a little under their usual height. */
static float fxLightWallTop(const OverviewMap *om, const uint8_t *heights,
                            int mx, int my) {
  bool half = scene3dGroundKindOfTile(om->tile[mx][my]) ==
              SCENE3D_GROUND_HALF_BUILDING;
  return fxWallTop(heights, mx, my) -
         (half ? SCENE3D_WALL_HEIGHT - SCENE3D_HALF_WALL_HEIGHT + 0.08f : 0.0f);
}

/* A light inside a building's square below its top, as a blast where a
 * shell hit a wall is, moved out of the nearest side of the square that
 * faces open ground, the side the shell came from, so that it lights that
 * side alone. */
static void fxLightOutOfWall(Scene3dBlastLight *l, const OverviewMap *om,
                             const uint8_t *heights) {
  static const int kStep[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
  int mx = (int)floorf(l->pos[0]), my = (int)floorf(l->pos[2]);
  int side, nearest = -1;
  float least = 2.0f;
  if (!fxIsWall(om, mx, my) ||
      l->pos[1] >= fxLightWallTop(om, heights, mx, my)) {
    return;
  }
  for (side = 0; side < 4; side++) {
    float d;
    if (fxIsWall(om, mx + kStep[side][0], my + kStep[side][1])) continue;
    d = side == 0 ? l->pos[0] - (float)mx
        : side == 1 ? (float)(mx + 1) - l->pos[0]
        : side == 2 ? l->pos[2] - (float)my
                    : (float)(my + 1) - l->pos[2];
    if (d < least) {
      least = d;
      nearest = side;
    }
  }
  if (nearest < 0) return;
  if (nearest == 0) l->pos[0] = (float)mx - 0.08f;
  if (nearest == 1) l->pos[0] = (float)(mx + 1) + 0.08f;
  if (nearest == 2) l->pos[2] = (float)my - 0.08f;
  if (nearest == 3) l->pos[2] = (float)(my + 1) + 0.08f;
}

/* The walls that stop a light: the map's buildings and half buildings within
 * its reach, joined into boxes of squares that stand equally high, the
 * SCENE3D_BLAST_WALLS nearest it kept. A square the light is in, below its
 * top, stops nothing, so a blast against a wall lights the street it went
 * off in. */
static void fxLightWalls(Scene3dBlastLight *l, const OverviewMap *om,
                         const uint8_t *heights) {
  float top[FX_WALL_GRID][FX_WALL_GRID];
  float best[SCENE3D_BLAST_WALLS] = { 0.0f };
  float reach = l->reach < 7.5f ? l->reach : 7.5f;
  int x0, z0, wide, deep, i, j, k;
  l->wallCount = 0;
  if (om == NULL) return;
  fxLightOutOfWall(l, om, heights);
  x0 = (int)floorf(l->pos[0] - reach);
  z0 = (int)floorf(l->pos[2] - reach);
  wide = (int)floorf(l->pos[0] + reach) - x0 + 1;
  deep = (int)floorf(l->pos[2] + reach) - z0 + 1;
  if (wide > FX_WALL_GRID) wide = FX_WALL_GRID;
  if (deep > FX_WALL_GRID) deep = FX_WALL_GRID;
  for (i = 0; i < wide; i++) {
    for (j = 0; j < deep; j++) {
      int mx = x0 + i, my = z0 + j;
      float dx, dz, t;
      top[i][j] = 0.0f;
      if (!fxIsWall(om, mx, my)) continue;
      dx = l->pos[0] < (float)mx ? (float)mx - l->pos[0]
           : l->pos[0] > (float)(mx + 1) ? l->pos[0] - (float)(mx + 1)
                                         : 0.0f;
      dz = l->pos[2] < (float)my ? (float)my - l->pos[2]
           : l->pos[2] > (float)(my + 1) ? l->pos[2] - (float)(my + 1)
                                         : 0.0f;
      if (dx * dx + dz * dz >= reach * reach) continue;
      t = fxLightWallTop(om, heights, mx, my);
      if (dx == 0.0f && dz == 0.0f && l->pos[1] < t) continue;
      top[i][j] = t;
    }
  }
  for (j = 0; j < deep; j++) {
    for (i = 0; i < wide; i++) {
      float t = top[i][j], dx, dz, d;
      int w = 1, h = 1, at;
      bool more = true;
      if (t <= 0.0f) continue;
      while (i + w < wide && fabsf(top[i + w][j] - t) < 1e-3f) w++;
      while (more && j + h < deep) {
        for (k = 0; k < w && more; k++) {
          more = fabsf(top[i + k][j + h] - t) < 1e-3f;
        }
        if (more) h++;
      }
      for (k = 0; k < w; k++) {
        int r;
        for (r = 0; r < h; r++) top[i + k][j + r] = 0.0f;
      }
      dx = l->pos[0] < (float)(x0 + i) ? (float)(x0 + i) - l->pos[0]
           : l->pos[0] > (float)(x0 + i + w) ? l->pos[0] - (float)(x0 + i + w)
                                             : 0.0f;
      dz = l->pos[2] < (float)(z0 + j) ? (float)(z0 + j) - l->pos[2]
           : l->pos[2] > (float)(z0 + j + h) ? l->pos[2] - (float)(z0 + j + h)
                                             : 0.0f;
      d = dx * dx + dz * dz;
      /* Kept nearest first. */
      at = l->wallCount;
      while (at > 0 && best[at - 1] > d) at--;
      if (at >= SCENE3D_BLAST_WALLS) continue;
      for (k = (l->wallCount < SCENE3D_BLAST_WALLS ? l->wallCount
                                                   : SCENE3D_BLAST_WALLS - 1);
           k > at; k--) {
        best[k] = best[k - 1];
        memcpy(l->walls[k], l->walls[k - 1], sizeof(l->walls[k]));
        l->wallTop[k] = l->wallTop[k - 1];
      }
      best[at] = d;
      l->walls[at][0] = (float)(x0 + i);
      l->walls[at][1] = (float)(z0 + j);
      l->walls[at][2] = (float)(x0 + i + w);
      l->walls[at][3] = (float)(z0 + j + h);
      l->wallTop[at] = t;
      if (l->wallCount < SCENE3D_BLAST_WALLS) l->wallCount++;
    }
  }
}

/* The light the effects placed in this build give, from each placement's
 * kind and stage: an explosion in its bright stages and a muzzle flash, and
 * in the full form a fire and a hot shell. Fires flicker gently, by a hash
 * of the clock's twelfths of a second and of where each is. In the full
 * form each is stopped by the walls nearest it (fxLightWalls); the plain
 * form looks for none, and its light passes them. */
static void fxNoteLights(Scene3dEntityState *es, const Scene3dPlacement *out,
                         int placed, const OverviewMap *om,
                         const uint8_t *heights) {
  /* How bright an explosion's light is stage by stage, and how hot. */
  static const float kBang[SCENE3D_EXPLOSION_STAGES] = {
    2.8f, 2.6f, 2.2f, 1.7f, 1.2f, 0.75f, 0.42f, 0.2f
  };
  static const float kFlash[SCENE3D_MUZZLE_FLASH_STAGES] = { 2.6f, 1.4f,
                                                             0.55f };
  uint32_t tick = (uint32_t)(es->clock * 12.0f);
  int level = fxBlastLight(es);
  bool full = level == SCENE3D_BLAST_LIGHT_FULL;
  int i;
  es->lightCount = 0;
  if (level == SCENE3D_BLAST_LIGHT_NONE || es->effectsOff) return;
  for (i = 0; i < placed; i++) {
    const Scene3dPlacement *p = &out[i];
    float scale = p->scale > 0.0f ? p->scale : 1.0f;
    float at[3];
    memcpy(at, p->pos, sizeof(at));
    if (p->kind == SCENE3D_MODEL_EXPLOSION) {
      int stage = p->param % SCENE3D_EXPLOSION_STAGES;
      bool big = false;
      float b, cool;
      if (p->param >= SCENE3D_EXPLOSION_STAGES &&
          p->param < SCENE3D_BLAST_PARAMS) {
        int which = p->param / SCENE3D_EXPLOSION_STAGES - 1;
        big = which / SCENE3D_BLAST_VARIANTS == SCENE3D_BLAST_BIG;
      }
      b = kBang[stage] * (big ? 1.5f : 1.0f);
      cool = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);
      at[1] += 0.08f * scale;
      fxAddLight(es, at, (big ? 3.4f : 2.5f) * scale, b,
                 b * (0.66f - 0.30f * cool), b * (0.34f - 0.26f * cool));
    } else if (p->kind == SCENE3D_MODEL_MUZZLE_FLASH) {
      /* A smaller flash (a pillbox's, a hit's) is dimmer. */
      float b = kFlash[p->param % SCENE3D_MUZZLE_FLASH_STAGES] * scale;
      fxAddLight(es, at, 2.0f, b, b * 0.70f, b * 0.38f);
    } else if (!full) {
      /* The plain form: blasts and gunfire alone. */
    } else if (p->kind == SCENE3D_MODEL_FLAME) {
      uint32_t h = fxHash(tick, (uint32_t)(at[0] * 64.0f),
                          (uint32_t)(at[2] * 64.0f));
      float b = 0.55f * scale * (0.78f + 0.44f * fxHashUnit(h, 8));
      at[1] += 0.15f * scale;
      fxAddLight(es, at, 1.7f, b, b * 0.48f, b * 0.16f);
    } else if (p->kind == SCENE3D_MODEL_SHELL &&
               p->param == SCENE3D_SHELL_HOT) {
      fxAddLight(es, at, 0.9f, 0.40f, 0.28f, 0.14f);
    }
  }
  for (i = 0; full && i < es->lightCount; i++) {
    fxLightWalls(&es->light[i], om, heights);
  }
}

/* How long an explosion pushes small things on the ground outward, in
 * seconds, and how far. */
#define FX_PUSH_BLAST_TIME  0.9f
#define FX_PUSH_BLAST_REACH 1.4f
/* How far round a tank and its fresh trail they are pressed down, and how
 * many seconds of the trail. */
#define FX_PUSH_TANK_REACH  0.42f
#define FX_PUSH_TRAIL_TIME  1.0f

/* What pushes small things on the ground aside at ultra quality, from the
 * tanks this build placed and the explosions it knows: tanks first. */
static void fxNotePushes(Scene3dEntityState *es) {
  int i;
  es->pushCount = 0;
  if (!fxFull(es) || es->effectsOff) return;
  for (i = 0; i < MAX_TANKS && es->pushCount < SCENE3D_PUSHES_MAX; i++) {
    const FxTank *t = &es->tank[i];
    Scene3dPush *p;
    float tx = t->footVel[0] * FX_PUSH_TRAIL_TIME;
    float tz = t->footVel[1] * FX_PUSH_TRAIL_TIME;
    float trail = sqrtf(tx * tx + tz * tz);
    if (!t->seen || (t->flags & SCENE3D_ENT_ON_BOAT)) continue;
    /* A trail no longer than a tank is long, so a fast one is not followed
       by a lane of flat grass. */
    if (trail > 1.2f) {
      tx *= 1.2f / trail;
      tz *= 1.2f / trail;
    }
    p = &es->push[es->pushCount++];
    p->pos[0] = t->x;
    p->pos[1] = t->y;
    p->pos[2] = t->z;
    p->tail[0] = t->x - tx;
    p->tail[1] = t->z - tz;
    p->reach = FX_PUSH_TANK_REACH;
    p->power = 1.0f;
    p->blast = false;
  }
  for (i = 0; i < FX_BANGS && es->pushCount < SCENE3D_PUSHES_MAX; i++) {
    float age = es->clock - es->bang[i].seenAt;
    Scene3dPush *p;
    if (es->bang[i].seenAt <= 0.0f || age < 0.0f || age >= FX_PUSH_BLAST_TIME) {
      continue;
    }
    p = &es->push[es->pushCount++];
    p->pos[0] = es->bang[i].x;
    p->pos[1] = 0.0f;
    p->pos[2] = es->bang[i].z;
    p->tail[0] = es->bang[i].x;
    p->tail[1] = es->bang[i].z;
    p->reach = FX_PUSH_BLAST_REACH;
    /* Thrown out at once, then springing back. */
    p->power = 1.0f - age / FX_PUSH_BLAST_TIME;
    p->power *= p->power;
    p->blast = true;
  }
}

int scene3dEntitiesPushesIn(const Scene3dEntityState *state, Scene3dPush *out,
                            int maxOut) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int count = es->pushCount < maxOut ? es->pushCount : maxOut;
  if (count > 0) memcpy(out, es->push, (size_t)count * sizeof(es->push[0]));
  return count;
}

int scene3dEntitiesLightsIn(const Scene3dEntityState *state,
                            Scene3dBlastLight *out, int maxOut) {
  const Scene3dEntityState *es = state != NULL ? state : &gDefault;
  int count = es->lightCount < maxOut ? es->lightCount : maxOut;
  if (count > 0) memcpy(out, es->light, (size_t)count * sizeof(es->light[0]));
  return count;
}

/* ---- raising the barrel ---- */

/* How quickly a barrel follows the ground ahead: the seconds it takes to go
   about two thirds of the way. */
#define FX_GUN_EASE  0.12f
/* A raise smaller than this, or this close to where it is going, is taken
   to be there: a barrel on level ground is not raised at all. */
#define FX_GUN_CLOSE 1e-4f

/* Where the ground ahead of a muzzle is read: squares past it, along the
   ground the way the tank faces. */
static const float kGunAimAt[] = { 0.35f, 0.55f, 0.75f, 1.0f,
                                   1.3f,  1.6f,  2.0f };

/* The tip of a barrel raised by lift, in the model's own space: the muzzle
   turned up about the point the gun parts turn about. */
static void fxGunTipLocal(const Scene3dFixedPoints *pts, float lift,
                          float out[3]) {
  float dy, dz, c, s;
  out[0] = 0.0f;
  if (lift == 0.0f || !pts->gunTurns) {
    out[1] = pts->muzzleHeight;
    out[2] = -pts->muzzleAhead;
    return;
  }
  dy = pts->muzzleHeight - pts->gunPivotHeight;
  dz = pts->gunPivotAhead - pts->muzzleAhead;
  c = cosf(lift);
  s = sinf(lift);
  /* As scene3d.vert.hlsl turns the gun parts: up at the front. */
  out[1] = pts->gunPivotHeight + dy * c - dz * s;
  out[2] = -pts->gunPivotAhead + dy * s + dz * c;
}

/* A point (w 1) or a way (w 0) of a tank's model, in its own space, as it
   is drawn in the world: turned to heading and leaned by pitch and roll
   about its middle on the ground at pos, as scene3dEntityModelMatrix
   places it with the lean in the matrix. */
static void fxTankPoint(const float pos[3], float heading, float pitch,
                        float roll, const float local[3], float w,
                        float out[3]) {
  float m[16], lean[16], v[4];
  scene3dMatModel(m, pos[0], pos[1], pos[2], heading, 1.0f);
  if (pitch != 0.0f || roll != 0.0f) {
    scene3dModelLeanMatrix(lean, pitch, roll);
    scene3dMatMul(m, m, lean);
  }
  scene3dMatTransform(v, m, local[0], local[1], local[2], w);
  out[0] = v[0];
  out[1] = v[1];
  out[2] = v[2];
}

/* Where the tip of a tank's barrel is in the world, raised by lift, and how
   steeply the barrel climbs there: height for each square along the ground.
   With nothing raised or leaned, the muzzle's own place on a level tank,
   with no climb. */
static float fxGunTip(const Scene3dEntityState *es, const float pos[3],
                      float heading, float pitch, float roll, float lift,
                      float tip[3]) {
  const Scene3dFixedPoints *pts = fxPoints(es);
  float local[3], way[3], dir[3], flat;
  if (pitch == 0.0f && roll == 0.0f && lift == 0.0f) {
    tip[0] = pos[0] + sinf(heading) * pts->muzzleAhead;
    tip[1] = pos[1] + pts->muzzleHeight;
    tip[2] = pos[2] - cosf(heading) * pts->muzzleAhead;
    return 0.0f;
  }
  fxGunTipLocal(pts, lift, local);
  fxTankPoint(pos, heading, pitch, roll, local, 1.0f, tip);
  way[0] = 0.0f;
  way[1] = sinf(lift);
  way[2] = -cosf(lift);
  fxTankPoint(pos, heading, pitch, roll, way, 0.0f, dir);
  flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
  return flat > 1e-3f ? dir[1] / flat : 0.0f;
}

/* How far a tank's barrel would be raised to point where its shells are
   drawn: at the steepest climb from its tip, unraised, to the muzzle's
   height over the ground at each of kGunAimAt, less the way the hull
   already points, held between level with the hull and
   SCENE3D_GUN_LIFT_MAX. 0 for a model with no gun part. */
static float fxGunAim(const Scene3dEntityState *es, const uint8_t *heights,
                      const Scene3dPlacement *p) {
  const Scene3dFixedPoints *pts = fxPoints(es);
  float aim = p->heading + p->turret;
  float fx = sinf(aim), fz = -cosf(aim);
  float tip[3], best = 0.0f, lift;
  size_t k;
  if (!pts->gunTurns) return 0.0f;
  lift = atanf(fxGunTip(es, p->pos, aim, p->pitch, p->roll, 0.0f, tip));
  for (k = 0; k < sizeof(kGunAimAt) / sizeof(kGunAimAt[0]); k++) {
    float d = kGunAimAt[k];
    float want = fxHeightAt(es, heights, tip[0] + fx * d, tip[2] + fz * d) +
                 pts->muzzleHeight;
    float a = atan2f(want - tip[1], d);
    if (k == 0 || a > best) best = a;
  }
  lift = best - lift;
  if (lift < FX_GUN_CLOSE) return 0.0f;
  return lift > SCENE3D_GUN_LIFT_MAX ? SCENE3D_GUN_LIFT_MAX : lift;
}

/* A tank on land's barrel this build: fxGunAim, eased from where it was over
   dt seconds, held where it is while no time passes, and taken as it is
   for a tank not worked out in the last build. */
static float fxGunLifted(Scene3dEntityState *es, const uint8_t *heights,
                         const Scene3dPlacement *p, float dt) {
  float want = fxGunAim(es, heights, p);
  float *lift = &es->gunLift[p->playerNum].lift;
  if (!es->gunLift[p->playerNum].known) {
    es->gunLift[p->playerNum].known = true;
    *lift = want;
  } else if (dt > 0.0f) {
    *lift += (want - *lift) * (1.0f - expf(-dt / FX_GUN_EASE));
    if (fabsf(want - *lift) < FX_GUN_CLOSE) *lift = want;
  }
  return *lift;
}

/* The height a shell at (x, z) that a barrel fired is drawn at: on the
   barrel's line, from its tip (tip, climbing slope, the tank facing
   heading), easing onto `path`, the height it is drawn at anyway, by
   SCENE3D_GUN_SHELL_JOIN past the tip along the ground, and on path from
   there. Short of the tip it is in the barrel. Where the barrel's line is
   level at the path's height, the path as it is. */
static float fxShellFromGun(const float tip[3], float slope, float heading,
                            float x, float z, float path) {
  float a = (x - tip[0]) * sinf(heading) - (z - tip[2]) * cosf(heading);
  float line, t;
  if (a >= SCENE3D_GUN_SHELL_JOIN) return path;
  line = tip[1] + slope * a;
  if (slope == 0.0f && fabsf(line - path) < FX_GUN_CLOSE) return path;
  t = a <= 0.0f ? 0.0f : a / SCENE3D_GUN_SHELL_JOIN;
  t = t * t * (3.0f - 2.0f * t);
  return line + (path - line) * t;
}

/* How a hull follows a turning aim (fxHull). The game turns a tank 1, 0.5
   or 0.25 256ths of a turn every 10 ms tick, by its ground (grass and road,
   forest, rubble and other rough ground), an eighth of that for the first
   six ticks a key is held: 100, 50 or 25 256ths a second, one sixteenth in
   0.16, 0.32 or 0.64 s.
   The aim's turn rate is measured from each change of the listed angle
   over the time since the one before, and smoothed over
   FX_HULL_RATE_EASE seconds: at 60 frames a second a tank on rough ground
   changes its angle every second or third frame, at grass speed by one or
   two 256ths a frame. */
#define FX_HULL_RATE_EASE 0.15f
/* The aim has stopped turning once it has gone unchanged for
   FX_HULL_STILL_STEPS times the time one 256th takes at the rate measured,
   but no less than FX_HULL_STILL_LEAST seconds (three frames at 60, and
   more than one at 20) and no more than FX_HULL_STILL_MOST: on rough
   ground that is 0.12 s, in forest 0.06 s and on grass 0.05 s. An aim that
   has changed only once since it stood still is taken to have stopped
   after FX_HULL_STILL_MOST. */
#define FX_HULL_STILL_STEPS 3.0f
#define FX_HULL_STILL_LEAST 0.05f
#define FX_HULL_STILL_MOST  0.3f
/* While the aim turns, the hull trails it by FX_HULL_TRAIL sixteenths and
   turns at the aim's own rate, a tenth faster for each tenth of a sixteenth
   it is further behind than that (FX_HULL_PULL), slower for each it is
   nearer, between FX_HULL_SLOWEST and FX_HULL_FASTEST times the aim's rate.
   The sixteenth the frame gives is the nearest to the aim, at most half a
   sixteenth ahead of it, and the listed angle is cut to a whole 256th, a
   sixteenth of a sixteenth: trailing by more than the two together, the
   hull never reaches the sixteenth asked for before the next one is, so it
   never stands still in a long turn. */
#define FX_HULL_TRAIL   0.65f
#define FX_HULL_PULL    1.0f
#define FX_HULL_SLOWEST 0.5f
#define FX_HULL_FASTEST 2.0f
/* A hull more than FX_HULL_CATCH of a sixteenth further behind than its
   trail, as when the aim turns faster all at once on coming off rough
   ground before the rate measured has caught up, turns at least one
   sixteenth in SCENE3D_HULL_EASE seconds for each sixteenth past that: a
   steady turn stays within a tenth of a sixteenth of its trail, so this
   never moves it. */
#define FX_HULL_CATCH   0.25f

/* A tank whose hull keeps to the way it travels
   (scene3dEntitiesSetHullFollowsIn), placed facing where it aims (p->heading,
   from its listed angle): its hull turned toward the sixteenth of a turn its
   listed frame says, `dir`, the shortest way round, never past it; and its
   turret's turn from the hull to the aim in p->turret.
   While the aim turns steadily the way the hull has to go, the hull turns
   with it at the aim's own rate, measured over the last builds, trailing
   it by FX_HULL_TRAIL of a sixteenth, so it reaches each sixteenth about
   when the next is asked for and moves without stopping through a long
   turn. Otherwise (the aim standing, or turning the other way, or a single
   jump) it turns one sixteenth in SCENE3D_HULL_EASE seconds, so a tank
   that stops ends exactly on its sixteenth. Either way it goes faster when
   it has fallen well behind: past a sixteenth from where it is going, or
   past FX_HULL_CATCH from its trail.
   Taken as it is for a tank not worked out in the last build or after a
   gap, and held while no time passes. False, p left alone, with the
   setting off or for a tank whose model, on land or on a boat as `boat`
   says, has no turret. The frame, not the angle, gives the sixteenth: the
   listed angle is cut to a whole number while the frame comes from the
   angle with its fraction, so near the edge of a sixteenth the two can
   differ by one. */
static bool fxHull(Scene3dEntityState *es, Scene3dPlacement *p, int dir,
                   bool boat, float dt) {
  const float step = TWO_PI_F / 16.0f;
  const float unit = TWO_PI_F / 256.0f;
  float aim = p->heading, want, *hull;
  if (!es->hullFollows || !(boat ? es->turretBoat : es->turretLand) ||
      p->playerNum >= MAX_TANKS) {
    return false;
  }
  want = (float)(dir & 15) * step;
  hull = &es->hull[p->playerNum].heading;
  if (!es->hull[p->playerNum].known || es->gap) {
    es->hull[p->playerNum].known = true;
    *hull = want;
    es->hull[p->playerNum].aim = aim;
    es->hull[p->playerNum].rate = 0.0f;
    es->hull[p->playerNum].still = 0.0f;
    es->hull[p->playerNum].turning = false;
  } else if (dt > 0.0f) {
    float *rate = &es->hull[p->playerNum].rate;
    float *still = &es->hull[p->playerNum].still;
    bool *turning = &es->hull[p->playerNum].turning;
    float moved = remainderf(aim - es->hull[p->playerNum].aim, TWO_PI_F);
    float gap = remainderf(want - *hull, TWO_PI_F);
    float speed = step / SCENE3D_HULL_EASE, most;

    /* How fast the aim turns. */
    es->hull[p->playerNum].aim = aim;
    if (moved != 0.0f) {
      if (*turning) {
        float took = *still + dt;
        float now = moved / took;
        if (*rate == 0.0f || (now > 0.0f) != (*rate > 0.0f)) {
          *rate = now;
        } else {
          *rate += (now - *rate) * (1.0f - expf(-took / FX_HULL_RATE_EASE));
        }
      }
      *turning = true;
      *still = 0.0f;
    } else if (*turning) {
      float wait = FX_HULL_STILL_MOST;
      *still += dt;
      if (*rate != 0.0f) {
        wait = FX_HULL_STILL_STEPS * unit / fabsf(*rate);
        if (wait < FX_HULL_STILL_LEAST) wait = FX_HULL_STILL_LEAST;
        if (wait > FX_HULL_STILL_MOST) wait = FX_HULL_STILL_MOST;
      }
      if (*still > wait) {
        *turning = false;
        *rate = 0.0f;
        *still = 0.0f;
      }
    }

    if (*rate != 0.0f && (gap > 0.0f) == (*rate > 0.0f)) {
      /* Turning with the aim: how far behind its trail it would be drawn
         if it turned at the aim's rate, sixteenths. */
      float behind =
          ((*rate > 0.0f ? remainderf(aim - *hull, TWO_PI_F)
                         : remainderf(*hull - aim, TWO_PI_F)) -
           fabsf(*rate) * dt) / step -
          FX_HULL_TRAIL;
      float pace = 1.0f + FX_HULL_PULL * behind;
      if (pace < FX_HULL_SLOWEST) pace = FX_HULL_SLOWEST;
      if (pace > FX_HULL_FASTEST) pace = FX_HULL_FASTEST;
      most = fabsf(*rate) * pace * dt;
      if (behind > FX_HULL_CATCH &&
          most < speed * (behind - FX_HULL_CATCH) * dt) {
        most = speed * (behind - FX_HULL_CATCH) * dt;
      }
    } else {
      most = speed * dt;
      if (fabsf(gap) > step) most *= fabsf(gap) / step;
    }
    if (fabsf(gap) <= most) {
      *hull = want;
    } else {
      *hull += gap > 0.0f ? most : -most;
      if (*hull < 0.0f) *hull += TWO_PI_F;
      if (*hull >= TWO_PI_F) *hull -= TWO_PI_F;
    }
  }
  p->heading = *hull;
  p->turret = remainderf(aim - *hull, TWO_PI_F);
  return true;
}

int scene3dEntitiesBuildIn(Scene3dEntityState *state, Scene3dPlacement *out,
                           int maxOut, const screenTanks *tanks,
                           const screenLgm *lgms, const screenBullets *bullets,
                           const OverviewMap *om, const uint8_t *heights) {
  Scene3dEntityState *es = fxOf(state);
  fxUsePalette(es);
  /* What a muzzle flash needs to know of each tank. */
  struct {
    float pos[3], heading, pitch;
    int   flash; /* stage, or -1 for none */
    int   slot;  /* its placement in `out`, or -1 */
    bool  fired; /* a new shell is at its muzzle */
    uint8_t player;
    /* A tank on land, wading or not: its roll and how far its barrel is
       raised, where the tip of its barrel is and how steeply the barrel
       climbs, height for each square along the ground (fxGunTip). */
    bool  land;
    float roll, lift, tip[3], slope;
  } gun[MAX_TANKS];
  bool present[MAX_TANKS];
  bool listed[MAX_TANKS]; /* each player's tank is in this build on land */
  bool hulled[MAX_TANKS]; /* its hull was worked out in this build (fxHull) */
  /* The shells in flight in this build, for the next to compare with. */
  struct {
    float   x, z;
    uint8_t frame;
    uint8_t owner;
  } shell[FX_SHELLS];
  int shells = 0;
  Scene3dPlacement spare;
  /* What the explosions of this build throw, at ultra quality. */
  FxThrow throws[FX_THROWS];
  int throwCount = 0;
  bool effects = !es->effectsOff;
  float dt = es->haveDt ? es->dt : FX_DEFAULT_DT;
  /* The fireballs in this build's lists, for the top halves. */
  float fires[FX_TOP_FIRES][2];
  int fireCount = 0;
  int guns = 0;
  int count = 0;
  /* The player's own tank has died: the caller says it is dead where the
     last build that was told anything was told it was alive. That makes its
     wreck, once, on this build whatever the step and whether or not builds
     were missed. Dead and said dead before, it makes nothing however the
     lists look. Said dead with nothing said before is a death only when
     this build can be compared with the last. */
  bool died;
  int i;

  if (!es->haveDt) es->gap = false;
  /* A pause is told three ways, any of which is enough: the caller's time
     step, the caller saying so, and the clock on the wall, which no caller
     can get wrong but one that steps its own time may turn off. The build
     after one starts from nothing. */
  {
    double wall = fxWallNow();
    if (es->gapNoted || (!es->wallOff && es->builtWall > 0.0 &&
                         wall - es->builtWall > FX_GAP_WALL)) {
      es->gap = true;
    }
    es->gapNoted = false;
    es->builtWall = wall;
  }
  died = es->selfTold && !es->selfAlive &&
         (es->saidKnown ? es->saidAlive : !es->gap && es->started);
  if (es->selfTold) {
    es->saidKnown = true;
    es->saidAlive = es->selfAlive;
    if (es->selfAlive) es->selfSank = false;
  }
  if (es->gap) fxForget(es, died);
  /* The first build has nothing before it to compare with. */
  if (!es->started) es->gap = true;
  /* Times kept from the clock read 0 as never, so it starts above that. */
  if (es->clock < 1.0f) es->clock = 1.0f;
  fxWrapClock(es);
  es->haveDt = false;
  es->built = true;
  if (effects) es->clock += dt;
  memset(present, 0, sizeof(present));
  memset(listed, 0, sizeof(listed));
  memset(hulled, 0, sizeof(hulled));
  /* A wake starts at its tank's stern only while the tank is in the build
     and on the water. */
  for (i = 0; i < MAX_TANKS; i++) es->trail[i].live = false;
  es->selfSeen = false;
  es->clearCount = 0;
  es->clearOwn = 0;
  es->clearSelf = -1;
  if (effects && om != NULL) fxWatchGround(es, om, heights, tanks);

  if (tanks != NULL) {
    for (i = 0; i < tanks->numTanksScreen && i < MAX_TANKS; i++) {
      const screenPosTank *t = &tanks->pos[i];
      Scene3dPlacement *p;
      uint8_t flags = 0;
      int dir = 0;
      float x, z;
      int clearAt;

      if (!scene3dEntityTankFrame(t->frame, &dir, &flags)) {
        /* The player's own tank is listed while it is dead, with a frame
           that draws nothing: that it was whole in the last build and is
           this now is the one death the lists do tell. */
        FxTank *own = t->playerNum < MAX_TANKS ? &es->tank[t->playerNum] : NULL;
        if (effects && own != NULL && t->frame == TANK_TRANSPARENT &&
            own->seen && (own->flags & SCENE3D_ENT_SELF) &&
            (es->selfTold ? died : !es->gap)) {
          fxWreck(es, own, om);
        }
        if (own != NULL) {
          own->seen = false;
          own->goneAt = 0.0f;
        }
        continue;
      }
      /* Away: nothing is placed and nothing is made of how it got there. It
         is not in this build, which the loop below reads as a tank gone. */
      if (offMap(t->mx, t->my)) continue;
      x = (float)t->mx + ((float)t->wx + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
      z = (float)t->my + ((float)t->wy + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
      if (kindAt(om, x, z) == SCENE3D_GROUND_FOREST) {
        flags |= SCENE3D_ENT_IN_TREES;
      }

      p = nextSlot(out, maxOut, count, &spare);
      gun[guns].slot = (out != NULL && count < maxOut) ? count : -1;
      count++;
      p->flags = flags;
      p->playerNum = t->playerNum;
      p->heading = scene3dEntityHeadingFromAngle(t->angle);
      if (fxHull(es, p, dir, (flags & SCENE3D_ENT_ON_BOAT) != 0, dt)) {
        hulled[p->playerNum] = true;
      }
      p->pos[0] = x;
      p->pos[2] = z;
      if (flags & SCENE3D_ENT_ON_BOAT) {
        p->kind = SCENE3D_MODEL_TANK_BOAT;
        p->pos[1] = fxHeightAt(es, heights, x, z) +
                    fxWaterLevelAt(es, om, x, z);
      } else {
        bool wading = isWaterKind(kindAt(om, x, z));
        p->kind = SCENE3D_MODEL_TANK;
        p->pos[1] = tankOnGround(
            es, heights, x, z, p->heading,
            heights == NULL && fxShapeLeans(om, x, z, p->heading), &p->pitch,
            &p->roll);
        if (!wading) fxSettle(es, om, heights, p, dt, effects);
        if (wading) {
          /* Wading: its tracks are under the water, on the bed's slope. */
          p->pos[1] += fxWaterLevelAt(es, om, x, z) - SCENE3D_WADE_DEPTH;
        } else if (p->playerNum < MAX_TANKS) {
          /* Its barrel raised to the ground ahead. */
          p->gun = fxGunLifted(es, heights, p, dt);
          listed[p->playerNum] = true;
        }
        if (!es->leanInMatrix) {
          p->param = (uint8_t)scene3dModelTankLeanParam(p->pitch, p->roll);
        }
      }
      setColour(p, (flags & SCENE3D_ENT_ENEMY)  ? kScene3dColourEnemy
                   : (flags & SCENE3D_ENT_ALLY) ? kScene3dColourAlly
                                                : kScene3dColourSelf);
      memcpy(p->name, t->playerName, sizeof(p->name));
      p->name[sizeof(p->name) - 1] = '\0';

      clearAt = fxClearing(es, x, p->pos[1] + SCENE3D_CLEARING_TANK_MIDDLE,
                           z, SCENE3D_CLEARING_TANK,
                           (flags & SCENE3D_ENT_SELF) != 0);
      if (flags & SCENE3D_ENT_SELF) {
        es->clearSelf = clearAt;
        es->selfSeen = true;
        es->selfSank = false;
        memcpy(es->selfPos, p->pos, sizeof(es->selfPos));
        es->selfHeading = p->heading + p->turret; /* where it aims */
      }
      if (effects) {
        fxTankMoved(es, p, om, heights, dt);
        if (p->playerNum < MAX_TANKS) {
          present[p->playerNum] = true;
          es->tank[p->playerNum].inSight = fxCannotHide(om, x, z);
        }
      }
      if (flags & SCENE3D_ENT_ON_BOAT) fxSwell(es, om, p);
      memcpy(gun[guns].pos, p->pos, sizeof(gun[guns].pos));
      if (flags & SCENE3D_ENT_ON_BOAT) {
        gun[guns].pos[1] += fxPoints(es)->boatDeck + p->swell[0];
      }
      /* The gun points where the tank aims, whichever way its hull is. */
      gun[guns].heading = p->heading + p->turret;
      gun[guns].pitch = p->pitch + p->swell[1];
      gun[guns].flash = -1;
      gun[guns].fired = false;
      gun[guns].player = p->playerNum;
      gun[guns].land = !(flags & SCENE3D_ENT_ON_BOAT);
      gun[guns].roll = p->roll;
      gun[guns].lift = p->gun;
      if (gun[guns].land) {
        gun[guns].slope = fxGunTip(es, p->pos, gun[guns].heading, p->pitch,
                                   p->roll, p->gun, gun[guns].tip);
      }
      guns++;
    }
  }
  /* A barrel not worked out in this build starts again from the ground as
     it finds it. */
  for (i = 0; i < MAX_TANKS; i++) {
    if (!listed[i]) es->gunLift[i].known = false;
    if (!hulled[i]) es->hull[i].known = false;
  }
  /* A tank that was in the last build and is not in this one has gone. Most
     that go have driven out of sight, into trees or out of the ground the
     player is shown, and those leave nothing. One that went from open ground
     in plain sight, which is still in plain sight, with an explosion that
     has just gone off on top of it, blew up. One lost there in deep sea with
     no boat leaves a wreck with no explosion, where the splashes are on
     (fxSplashesOn). Another player's tank that dies any other way leaves no
     wreck, which is better than a wreck where no tank died. */
  for (i = 0; effects && i < MAX_TANKS; i++) {
    FxTank *t = &es->tank[i];
    bool own;
    int k;
    if (present[i] || !t->seen) continue;
    t->seen = false;
    t->goneAt = 0.0f;
    if (es->gap && !(died && (t->flags & SCENE3D_ENT_SELF))) continue;
    /* The player's own tank is not in every list while it lives: the lists
       hold only what stands on ground shown live, and while the player
       watches a pillbox, a base or an ally under a rule that shows the one
       thing watched, the ground round their own tank is not. So its going is
       its death only when the caller says the tank is dead and had not
       said so before. Told it is alive, or dead still, nothing happened. Told nothing, it is held to an explosion on
       its place like any other tank, without the tests for driving out of
       sight, which the player's own tank cannot do. */
    own = (t->flags & SCENE3D_ENT_SELF) != 0;
    if (own && es->selfTold) {
      if (died) fxWreck(es, t, om);
      continue;
    }
    if (!own && (!t->inSight || !fxCannotHide(om, t->x, t->z))) continue;
    /* In deep sea with no boat, it has gone down: no explosion comes. */
    if (fxSplashesOn(es) && fxInDeepWater(t, om)) {
      fxWreck(es, t, om);
      continue;
    }
    t->goneAt = es->clock;
    for (k = 0; k < FX_BANGS; k++) {
      float dx = es->bang[k].x - t->x, dz = es->bang[k].z - t->z;
      /* A mine's explosion is listed by its square, so one on the tank's
         own square may be half a square off it either way. */
      if (es->bang[k].seenAt > 0.0f && es->bang[k].fresh &&
          es->clock - es->bang[k].seenAt <= FX_WRECK_WAIT &&
          fabsf(dx) <= FX_WRECK_NEAR && fabsf(dz) <= FX_WRECK_NEAR) {
        fxWreck(es, t, om);
        break;
      }
    }
  }

  if (effects) fxBoatSplashes(es, om, heights);
  for (i = 0; i < FX_BUILDERS; i++) es->builder[i].claimed = false;
  /* The tiles each builder stood on were read from another map: there is
     nothing to compare them with. */
  if (om != es->tileMap) {
    for (i = 0; i < FX_BUILDERS; i++) es->builder[i].knowsTile = false;
    es->tileMap = om;
  }
  /* The work on a square goes on only while a builder on foot is near it,
     and is ended before anyone is placed on it. */
  if (effects) {
    float feet[FX_FEET][2];
    int feetCount = 0;
    screenLgm q;
    for (q = lgms != NULL ? *lgms : NULL; q != NULL && feetCount < FX_FEET;
         q = q->next) {
      if (offMap(q->mx, q->my) ||
          !(q->frame == LGM0 || q->frame == LGM1 || q->frame == LGM2)) {
        continue;
      }
      feet[feetCount][0] =
          (float)q->mx + ((float)q->wx + WORLD_PER_PIXEL * 0.5f) / WORLD_PER_SQUARE;
      feet[feetCount][1] =
          (float)q->my + ((float)q->wy + WORLD_PER_PIXEL * 0.5f) / WORLD_PER_SQUARE;
      feetCount++;
    }
    fxCheckSites(es, om, heights, (const float (*)[2])feet, feetCount);
  } else {
    /* With the effects off nothing is being built, and nothing is left to
       go on once they are on again. */
    memset(es->site, 0, sizeof(es->site));
    memset(es->flock, 0, sizeof(es->flock));
    fxClearHurtSmoke(es);
  }
  if (lgms != NULL) {
    screenLgm q;
    for (q = *lgms; q != NULL; q = q->next) {
      Scene3dPlacement *p;
      /* The list rounds down to a game pixel, so the man is taken to be at
         the middle of it, as the 2D painter does. */
      float x = (float)q->mx +
                ((float)q->wx + WORLD_PER_PIXEL * 0.5f) / WORLD_PER_SQUARE;
      float z = (float)q->my +
                ((float)q->wy + WORLD_PER_PIXEL * 0.5f) / WORLD_PER_SQUARE;
      bool onFoot = q->frame == LGM0 || q->frame == LGM1 || q->frame == LGM2;
      int slot;
      if (offMap(q->mx, q->my)) continue;
      p = nextSlot(out, maxOut, count, &spare);
      count++;
      setColour(p, kScene3dColourPlain);
      /* The player's own builder, where the list marks him so: his
         outline's colour. No other builder says whose he is. */
      p->flags = q->own ? SCENE3D_ENT_SELF : 0;
      if (onFoot) {
        /* Where the 2D view draws him, on the ground, even inside a wall or
           a pillbox he builds: what stands round him is drawn see-through
           over him, with his outline (scene3d_gpu.c,
           scene3dWallsSeeThrough). */
        p->kind = SCENE3D_MODEL_BUILDER;
        p->pos[1] = fxHeightAt(es, heights, x, z);
      } else {
        /* A whole-square sprite drawn from its corner. */
        x += 0.5f;
        z += 0.5f;
        p->kind = SCENE3D_MODEL_BUILDER_CHUTE;
        p->pos[1] = fxHeightAt(es, heights, x, z) + SCENE3D_CHUTE_HEIGHT;
      }
      p->pos[0] = x;
      p->pos[2] = z;
      fxClearing(es, x, p->pos[1] + SCENE3D_CLEARING_BUILDER_MIDDLE, z,
                 SCENE3D_CLEARING_BUILDER, q->own != 0);
      if (!effects) continue;
      slot = fxBuilder(es, p, dt);
      if (slot < 0) continue;
      {
        /* Landed from his parachute, seen to: he comes down the last of the
           way and it falls in round him. */
        bool wasChute = es->builder[slot].chute;
        es->builder[slot].chute = !onFoot;
        if (!onFoot) {
          es->builder[slot].landedAt = 0.0f;
        } else if (wasChute && !es->gap && om != NULL &&
                   fxInSight(om, (int)x, (int)z)) {
          fxLanded(es, slot, p->heading);
        }
        if (onFoot && es->builder[slot].landedAt > 0.0f &&
            es->landing == SCENE3D_LANDING_HOVER) {
          /* Riding his craft down the last of the way, level, which then
             sets him down and rises away. */
          float age = es->clock - es->builder[slot].landedAt;
          if (age < FX_HOVER_DROP) {
            p->kind = SCENE3D_MODEL_BUILDER_CHUTE;
            p->param = 0;
            p->heading = es->builder[slot].landHeading;
            p->pos[1] += fxHoverDropHeight(age);
            p->roll = 0.0f;
            p->pitch = 0.0f;
          } else {
            fxHoverDown(es, slot, p, kindAt(om, x, z));
          }
        } else if (onFoot && es->builder[slot].landedAt > 0.0f) {
          float age = es->clock - es->builder[slot].landedAt;
          if (age < FX_LAND_DROP) {
            float left = 1.0f - age / FX_LAND_DROP;
            p->kind = SCENE3D_MODEL_BUILDER_CHUTE;
            p->param = 0;
            p->heading = es->builder[slot].landHeading;
            p->pos[1] += SCENE3D_CHUTE_HEIGHT * left;
            p->roll = 0.10f * left * sinf(es->clock * 2.3f + (float)slot);
            p->pitch = 0.06f * left * sinf(es->clock * 1.7f + 1.0f +
                                           (float)slot);
          } else {
            fxLandedDown(es, slot, p, kindAt(om, x, z));
          }
        }
      }
      if (om == NULL) continue;
      if (onFoot) {
        /* The square under him changed while he stood on it: he has built
           something there. Both are on the player's screen. */
        int mx = (int)x, my = (int)z;
        uint8_t tile = om->tile[mx][my];
        FxSite *site;
        if (fxFull(es)) fxBuilderDust(es, &es->builder[slot].walked,
                                     &es->builder[slot].dustAt, p,
                                     kindAt(om, x, z));
        bool mine = (om->flags[mx][my] & OVERVIEW_F_MINE) != 0;
        if (es->builder[slot].knowsTile && es->builder[slot].tileX == mx &&
            es->builder[slot].tileY == my && fxInSight(om, mx, my)) {
          if (es->builder[slot].tile != tile) {
            fxStartSite(es, om, heights, mx, my, es->builder[slot].tile,
                        tile, false);
          } else if (mine && !es->builder[slot].tileMine) {
            /* A mine the player is shown has appeared under him: he has
               laid it. */
            fxStartSite(es, om, heights, mx, my, tile, tile, true);
          }
        }
        es->builder[slot].knowsTile = true;
        es->builder[slot].tileX = (uint8_t)mx;
        es->builder[slot].tileY = (uint8_t)my;
        es->builder[slot].tile = tile;
        es->builder[slot].tileMine = mine;
        /* At work while he stands on the middle of a square being built. */
        site = fxSiteAt(es, mx, my);
        if (site != NULL &&
            fabsf(x - ((float)mx + 0.5f)) < FX_WORK_REACH &&
            fabsf(z - ((float)my + 0.5f)) < FX_WORK_REACH) {
          fxAtWork(es, p, site);
        }
      } else {
        es->builder[slot].knowsTile = false;
      }
    }
  }
  for (i = 0; i < FX_BUILDERS; i++) {
    if (!es->builder[i].claimed) es->builder[i].used = false;
  }

  if (bullets != NULL) {
    screenBullets q;
    /* The fireballs first, wherever they come in the list, so that a trail
       listed before its fireball is known for one. */
    for (q = *bullets; effects && q != NULL; q = q->next) {
      if (fxIsExplosionFrame(q->frame) && !offMap(q->mx, q->my) &&
          (fxIsFireballEntry(q->wx, q->wy) ||
           fxIsAlignedFireball(es, *bullets, q, true))) {
        float fx = (float)q->mx + (float)q->wx / WORLD_PER_SQUARE;
        float fz = (float)q->my + (float)q->wy / WORLD_PER_SQUARE;
        fxFireAt(es, fx, fz);
        if (fireCount < FX_TOP_FIRES) {
          fires[fireCount][0] = fx;
          fires[fireCount][1] = fz;
          fireCount++;
        }
      }
    }
    for (q = *bullets; q != NULL; q = q->next) {
      Scene3dPlacement *p;
      float x = (float)q->mx + (float)q->wx / WORLD_PER_SQUARE;
      float z = (float)q->my + (float)q->wy / WORLD_PER_SQUARE;
      bool isNew;
      /* A new shell's pillbox (fxPillShotFrom), how far behind it, and
         whether a tank took the shell for its own. */
      int pillX = 0, pillY = 0;
      float pillBehind = -1.0f;
      bool tankTook = false;
      /* The player whose tank fired it, as far as is known, and how far
         ahead of that tank it was when new. */
      uint8_t owner = SCENE3D_NO_PLAYER;
      float nearest;

      if (offMap(q->mx, q->my)) continue;

      if (q->frame >= SHELL_DIR0 && q->frame <= SHELL_DIR15) {
        p = nextSlot(out, maxOut, count, &spare);
        count++;
        p->kind = SCENE3D_MODEL_SHELL;
        p->param = (uint8_t)(fxFull(es) ? SCENE3D_SHELL_HOT : 0);
        p->heading = fxShellHeading(q);
        /* Drawn at the muzzle's height. Where it is on the map is the
           game's, as listed. */
        p->pos[1] = fxHeightAt(es, heights, x, z) + fxPoints(es)->muzzleHeight;
        /* Whether it is new: no shell of the last build lies a step behind
           it on its own line. */
        {
          float sx = sinf(p->heading), sz = -cosf(p->heading);
          isNew = !es->gap;
          owner = SCENE3D_NO_PLAYER;
          for (i = 0; i < es->shellCount && isNew; i++) {
            float bx = x - es->shell[i].x, bz = z - es->shell[i].z;
            float along = bx * sx + bz * sz;
            if (es->shell[i].frame == q->frame && along > -0.1f &&
                along < 1.5f && fabsf(bx * sz - bz * sx) < 0.2f) {
              isNew = false;
              owner = es->shell[i].owner;
            }
          }
        }
        if (effects && isNew) {
          pillBehind = fxPillShotFrom(om, x, z, p->heading, &pillX, &pillY);
        }
        /* A shell just ahead of a tank and going the way it faces is that
           tank's while it is new, and for a moment after. A shell that
           passes a tank from behind was never new there. A new one that a
           pillbox is nearer behind is the pillbox's. A new one is drawn as
           fired by the nearest such tank, and stays that tank's shell while
           it flies. */
        nearest = -1.0f;
        for (i = 0; i < guns; i++) {
          float fx = sinf(gun[i].heading), fz = -cosf(gun[i].heading);
          float dx = x - gun[i].pos[0], dz = z - gun[i].pos[2];
          float ahead = dx * fx + dz * fz;
          float aside = fabsf(dx * fz - dz * fx);
          float turn = fabsf(remainderf(p->heading - gun[i].heading, TWO_PI_F));
          int stage;
          if (ahead < 0.05f || ahead > FX_FLASH_REACH || aside > 0.25f ||
              turn > 0.30f ||
              (isNew && pillBehind > 0.0f && pillBehind < ahead)) {
            continue;
          }
          stage = (int)(ahead / FX_FLASH_REACH *
                        (float)SCENE3D_MUZZLE_FLASH_STAGES);
          if (stage >= SCENE3D_MUZZLE_FLASH_STAGES) {
            stage = SCENE3D_MUZZLE_FLASH_STAGES - 1;
          }
          if (gun[i].flash < 0 || stage < gun[i].flash) gun[i].flash = stage;
          if (isNew) gun[i].fired = tankTook = true;
          if (isNew && (nearest < 0.0f || ahead < nearest)) {
            nearest = ahead;
            owner = gun[i].player;
          }
        }
        if (pillBehind > 0.0f && !tankTook) {
          fxPillFired(es, heights, pillX, pillY, p->heading);
        }
        /* Fired by a tank on land in this build: out of its barrel and onto
           the usual path. */
        for (i = 0; owner != SCENE3D_NO_PLAYER && i < guns; i++) {
          if (gun[i].player == owner) {
            if (gun[i].land) {
              p->pos[1] = fxShellFromGun(gun[i].tip, gun[i].slope,
                                         gun[i].heading, x, z, p->pos[1]);
            }
            break;
          }
        }
        if (shells < FX_SHELLS) {
          shell[shells].x = x;
          shell[shells].z = z;
          shell[shells].frame = q->frame;
          shell[shells].owner = owner;
          shells++;
        }
      } else if (q->frame >= SHELL_EXPLOSION8 && q->frame <= SHELL_EXPLOSION1) {
        int stage = SHELL_EXPLOSION1 - q->frame;
        float seenAt = 0.0f;
        bool onWater;
        bool fireball = fxIsFireballEntry(q->wx, q->wy) ||
                        (effects ? fxIsFireball(es, x, z)
                                 : fxIsAlignedFireball(es, *bullets, q, false));
        /* A shell's or a mine's explosion is listed at the corner of a
           square round it. A tank's fireball and the trail it leaves are
           listed at their middle, in the same frames. */
        if (!fireball) {
          x += 0.5f;
          z += 0.5f;
        }
        onWater = isWaterKind(kindAt(om, x, z));
        p = nextSlot(out, maxOut, count, &spare);
        count++;
        p->param = (uint8_t)stage;
        if (effects && onWater) {
          p->kind = SCENE3D_MODEL_SPLASH;
          p->pos[1] = fxHeightAt(es, heights, x, z) +
                      fxWaterLevelAt(es, om, x, z);
          if (es->waterFire) {
            /* Drawn as on land as well, to set the two side by side. */
            int none = FX_THROWS;
            Scene3dPlacement *f = nextSlot(out, maxOut, count, &spare);
            count++;
            f->kind = SCENE3D_MODEL_EXPLOSION;
            f->param = (uint8_t)stage;
            f->pos[0] = x;
            f->pos[1] = p->pos[1] - fxWaterLevelAt(es, om, x, z) +
                        SCENE3D_EXPLOSION_HEIGHT;
            f->pos[2] = z;
            setColour(f, kScene3dColourPlain);
            if (fxFull(es)) {
              fxUltraBang(es, f, x, z, stage, false, fireball, 0.0f, om, throws,
                          &none);
            }
          }
        } else {
          p->kind = SCENE3D_MODEL_EXPLOSION;
          p->pos[1] =
              fxHeightAt(es, heights, x, z) + SCENE3D_EXPLOSION_HEIGHT;
        }
        if (effects &&
            fxBang(es, x, p->pos[1], z, stage, onWater, om, heights, &seenAt) &&
            fxFull(es) && !es->skinBursts && !onWater) {
          fxBurnFromBang(es, x, p->pos[1] - SCENE3D_EXPLOSION_HEIGHT, z,
                         stage, fireball, om);
        }
        if (fxFull(es)) {
          fxUltraBang(es, p, x, z, stage, onWater && effects, fireball, seenAt,
                      om, throws, &throwCount);
        }
      } else {
        continue;
      }
      setColour(p, kScene3dColourPlain);
      p->pos[0] = x;
      p->pos[2] = z;
    }
  }

  /* The top halves go with their fireballs, after every wreck of this build
     has been made. */
  if (effects) fxTopsFollow(es, fires, fireCount, om, heights, dt);

  es->selfTold = false;
  /* Tanks hit: read while the last build's shells are still remembered. */
  for (i = 0; effects && i < guns; i++) {
    if (gun[i].player < MAX_TANKS) {
      fxHitNote(es, &es->tank[gun[i].player], gun[i].pos, gun[i].heading);
    }
  }
  if (effects) {
    memcpy(es->shell, shell, sizeof(es->shell[0]) * (size_t)shells);
    es->shellCount = shells;
    es->listedCount = 0;
    if (bullets != NULL) {
      screenBullets q;
      for (q = *bullets; q != NULL && es->listedCount < FX_LISTED;
           q = q->next) {
        if (!fxIsExplosionFrame(q->frame)) continue;
        es->listed[es->listedCount].x =
            (uint16_t)((unsigned)q->mx * 256u + (unsigned)q->wx);
        es->listed[es->listedCount].z =
            (uint16_t)((unsigned)q->my * 256u + (unsigned)q->wy);
        es->listedCount++;
      }
    }
    es->started = true;
  }
  if (!effects) {
    scene3dMeshClear(&es->wakeMesh);
    es->lightCount = 0;
    es->pushCount = 0;
    return count;
  }

  for (i = 0; i < guns; i++) {
    Scene3dPlacement *p;
    float reach = fxPoints(es)->muzzleAhead;
    bool fired = false;
    FxTank *t = gun[i].player < MAX_TANKS ? &es->tank[gun[i].player] : NULL;
    if (t != NULL) {
      /* The gun runs back as it fires and out again after. */
      if (gun[i].fired) {
        if (t->firedAt <= 0.0f || es->clock - t->firedAt > FX_FLASH_TIME) {
          fired = true;
          t->recoil = 1.0f;
          /* The tank rocks back, and its aerial's tip goes on forward. */
          if (fxMotion(es)) {
            fxAerialKick(t, FX_AERIAL_KICK, 0.0f);
            t->rockAt = es->clock;
          }
        }
        t->firedAt = es->clock;
      }
      if (t->firedAt <= 0.0f || es->clock - t->firedAt > FX_FLASH_TIME) {
        gun[i].flash = -1;
      }
      if (gun[i].slot >= 0) {
        Scene3dPlacement *hull = &out[gun[i].slot];
        float rock = fxRock(es, t, hull->kind == SCENE3D_MODEL_TANK_BOAT);
        hull->anim[SCENE3D_ANIM_RECOIL] = t->recoil * t->recoil;
        if (rock != 0.0f) {
          hull->pitch += rock;
          if (hull->kind == SCENE3D_MODEL_TANK && !es->leanInMatrix) {
            hull->param =
                (uint8_t)scene3dModelTankLeanParam(hull->pitch, hull->roll);
          }
          gun[i].pitch += rock;
        }
      }
      fxDrawHit(es, t, gun[i].slot >= 0 ? &out[gun[i].slot] : NULL,
                gun[i].pos, gun[i].heading, out, maxOut, &count, &spare);
      t->recoil -= dt / FX_RECOIL_TIME;
      if (t->recoil < 0.0f) t->recoil = 0.0f;
    }
    if (t == NULL) gun[i].flash = -1;
    if (fxFull(es) && t != NULL) fxUltraHurtFire(es, &gun[i].pos[0],
                                                gun[i].heading, gun[i].player,
                                                i, out, maxOut, &count, &spare);
    if (gun[i].flash < 0) continue;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_MUZZLE_FLASH,
                gun[i].flash + (fxFull(es) ? SCENE3D_FLASH_FULL : 0),
                kScene3dColourPlain);
    p->heading = gun[i].heading;
    if (gun[i].land) {
      /* At the tip of the barrel, leaned and raised as it is drawn. */
      fxGunTip(es, gun[i].pos, gun[i].heading, gun[i].pitch, gun[i].roll,
               gun[i].lift, p->pos);
    } else {
      p->pos[0] = gun[i].pos[0] + sinf(gun[i].heading) * reach;
      p->pos[1] = gun[i].pos[1] + fxPoints(es)->muzzleHeight +
                  sinf(gun[i].pitch) * reach;
      p->pos[2] = gun[i].pos[2] - cosf(gun[i].heading) * reach;
    }
    if (fxFull(es)) {
      fxUltraGun(es, p, gun[i].pitch + gun[i].lift, gun[i].flash, fired,
                 gun[i].slot >= 0 &&
                     (out[gun[i].slot].flags & SCENE3D_ENT_SELF) != 0,
                 om, heights, out, maxOut, &count, &spare);
    }
  }
  fxDrawPillShots(es, heights, out, maxOut, &count, &spare);
  /* What this build's explosions throw. */
  for (i = 0; i < throwCount; i++) {
    Scene3dPlacement *p = fxPlace(out, maxOut, &count, &spare,
                                  SCENE3D_MODEL_DEBRIS, throws[i].param,
                                  throws[i].rgba);
    memcpy(p->pos, throws[i].pos, sizeof(p->pos));
    p->heading = throws[i].heading;
    p->scale = throws[i].scale;
  }
  fxDrawBlasts(es, out, maxOut, &count, &spare);
  if (fxFull(es)) {
    fxDrawBurns(es, dt, out, maxOut, &count, &spare);
  } else {
    memset(es->burn, 0, sizeof(es->burn));
  }

  /* The top halves of wrecks, in the air with their fireballs. */
  for (i = 0; i < FX_TOPS; i++) {
    FxTop *t = &es->top[i];
    Scene3dPlacement *p;
    if (!t->used || t->half.scale <= 0.0f) continue;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_WRECK,
                SCENE3D_WRECK_TOP, es->colours.kChar);
    memcpy(p->pos, t->half.pos, sizeof(p->pos));
    p->heading = t->half.heading;
    p->pitch = t->half.pitch;
    p->roll = t->half.roll;
    p->scale = t->half.scale;
    {
      float sunk = fxTopSunk(es, t);
      if (sunk > 0.0f) p->pos[1] -= sunk;
    }
    /* Lying on the ground it no longer burns. */
    if (t->half.down) continue;
    /* It burns as it goes: a tongue of fire on it, upright whichever way
       it turns, and at ultra quality embers off it. */
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_FLAME,
                (fxFull(es) ? SCENE3D_FLAME_FULL : 0) +
                    ((int)(es->clock * 12.0f) + i) % SCENE3D_FLAME_STAGES,
                kScene3dColourPlain);
    memcpy(p->pos, t->half.pos, sizeof(p->pos));
    p->pos[1] -= 0.05f;
    p->heading = t->half.heading;
    p->scale = 0.55f * t->half.scale / SCENE3D_TOP_SCALE;
    if (fxFull(es)) {
      p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_SPARKS,
                  SCENE3D_EMBERS + ((int)(es->clock * 9.0f) + i) %
                                       SCENE3D_EMBER_PHASES,
                  kScene3dColourPlain);
      memcpy(p->pos, t->half.pos, sizeof(p->pos));
      p->heading = t->half.heading;
      p->scale = 0.7f * t->half.scale / SCENE3D_TOP_SCALE;
    }
  }

  /* Wrecks: the hull, fire on it for most of its time and smoke off it. At
     ultra quality its column of smoke goes on rising once the hull has gone,
     until the last of it is up and away. */
  for (i = 0; i < FX_WRECKS; i++) {
    FxSpot *w = &es->wreck[i];
    Scene3dPlacement *p;
    float age;
    int k;
    if (!w->used) continue;
    age = es->clock - w->born;
    if (age >= (w->param != 0 ? (fxSplashesOn(es) ? FX_SINK_BUBBLES_END
                                                  : FX_SINK_LIFE)
                : fxFull(es) ? FX_WRECK_LIFE + FX_COLUMN_LIFE
                            : FX_WRECK_LIFE)) {
      w->used = false;
      continue;
    }
    if (w->param != 0 && age >= FX_SINK_LIFE) {
      /* The hull has gone under: the last of its air is still coming up. */
      fxDrawSinkBubbles(es, om, w, age, heights, out, maxOut, &count, &spare);
      continue;
    }
    if (w->param == 0 && age >= FX_WRECK_LIFE) {
      fxUltraWreckFire(es, w, i, age, dt, out, maxOut, &count, &spare);
      continue;
    }
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_WRECK,
                es->wreckBroken[i] ? SCENE3D_WRECK_HULL : 0, es->colours.kChar);
    memcpy(p->pos, w->pos, sizeof(p->pos));
    p->heading = w->heading;
    if (w->param != 0) {
      /* Lost on the water: it settles, tips its bow up and slides under,
         with white water round it until it has gone. */
      float part = age / FX_SINK_LIFE;
      p->pos[1] -= 0.06f + 0.50f * part * part;
      p->pitch = 0.75f * part;
      p->roll = 0.25f * part;
      if (w->param == 2) {
        /* Lost on a boat: the boat's hull goes down the same way with the
           wreck on its deck, so what sinks is a boat with a tank on it. */
        Scene3dPlacement *hull = fxPlace(out, maxOut, &count, &spare,
                                         SCENE3D_MODEL_BOAT, 0,
                                         kScene3dColourPlain);
        memcpy(hull->pos, p->pos, sizeof(hull->pos));
        hull->heading = p->heading;
        hull->pitch = p->pitch;
        hull->roll = p->roll;
        p->pos[1] += fxPoints(es)->boatDeck * cosf(p->pitch);
      }
      w->scale -= dt; /* here: seconds until the next spray */
      if (w->scale <= 0.0f && part < 0.8f) {
        float turn = fxRandom(es) * TWO_PI_F;
        FxPuff *s = fxAddPuff(es, w->pos[0] + sinf(turn) * 0.22f,
                              w->pos[1] + 0.04f, w->pos[2] - cosf(turn) * 0.22f,
                              0.45f, 0.30f, 0.55f, es->colours.kWake);
        s->scale = 0.55f;
        w->scale = 0.12f;
      }
      fxDrawSinkBubbles(es, om, w, age, heights, out, maxOut, &count, &spare);
      continue;
    }
    /* It sinks into the ground over its last second. */
    if (age > FX_WRECK_LIFE - 1.0f) {
      p->pos[1] -= 0.30f * (age - (FX_WRECK_LIFE - 1.0f));
    }
    if (fxFull(es)) {
      fxUltraWreckFire(es, w, i, age, dt, out, maxOut, &count, &spare);
      continue;
    }
    for (k = 0; k < 2 && age < FX_WRECK_LIFE - 1.6f; k++) {
      float turn = w->heading + (k == 0 ? 0.6f : 3.6f);
      p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_FLAME,
                  ((int)(es->clock * 11.0f) + k * 2 + i) % SCENE3D_FLAME_STAGES,
                  kScene3dColourPlain);
      p->pos[0] = w->pos[0] + sinf(turn) * 0.13f;
      p->pos[1] = w->pos[1] + 0.20f;
      p->pos[2] = w->pos[2] - cosf(turn) * 0.13f;
      p->scale = age < 3.5f ? 1.0f : 1.0f - 0.5f * (age - 3.5f) / 2.0f;
    }
    w->scale -= dt; /* here: seconds until its next puff of smoke */
    if (w->scale <= 0.0f && age < FX_WRECK_LIFE - 1.0f) {
      FxPuff *s = fxAddPuff(es, w->pos[0], w->pos[1] + 0.40f, w->pos[2], 0.60f,
                            0.20f, 1.5f, es->colours.kPillSmokeDead);
      s->scale = 0.85f;
      w->scale = 0.22f;
    }
  }

  /* Trees on their way down: over, then into the ground. */
  for (i = 0; i < FX_FELLED; i++) {
    FxSpot *f = &es->felled[i];
    Scene3dPlacement *p;
    float age, part;
    if (!f->used) continue;
    if (f->param >= SCENE3D_TREE_FELLED && f->rgba[0] != 0) fxAimFelled(es, f);
    age = es->clock - f->born;
    if (age >= FX_FELL_LIFE) {
      f->used = false;
      continue;
    }
    if (age < 0.0f) age = 0.0f;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_TREE, f->param,
                kScene3dColourPlain);
    memcpy(p->pos, f->pos, sizeof(p->pos));
    p->heading = f->heading;
    p->scale = f->scale;
    part = fxClamp01(age / FX_FELL_TIME);
    /* Slowly at first, as a tree goes; a stump stands. */
    p->pitch = f->rgba[2] == FX_FELL_STANDS ? 0.0f : -1.45f * part * part;
    if (age > FX_FELL_TIME) {
      p->pos[1] -= 0.30f * (age - FX_FELL_TIME) / (FX_FELL_LIFE - FX_FELL_TIME);
    }
  }

  /* Leaves in the air: they drift down slowly with the wind, swirling and
     fluttering, settle and wither away. */
  for (i = 0; i < FX_LEAVES; i++) {
    FxSpot *l = &es->leaves[i];
    Scene3dPlacement *p;
    float age, ground, drop, swirl, size;
    if (!l->used) continue;
    age = es->clock - l->born;
    if (age >= FX_LEAF_LIFE) {
      l->used = false;
      continue;
    }
    if (age < 0.0f) continue;
    swirl = (float)l->param * 0.0246f;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_DEBRIS,
                SCENE3D_LEAVES + ((int)(age * 9.0f) + l->param) %
                                     SCENE3D_LEAF_PHASES,
                l->rgba);
    ground = fxHeightAt(es, heights, l->pos[0], l->pos[2]) + 0.06f;
    drop = l->pos[1] - (0.10f + 0.16f * age) * age;
    p->pos[0] = l->pos[0] + FX_WIND_X * 0.30f * age +
                0.10f * sinf(age * 2.3f + swirl);
    p->pos[1] = drop > ground ? drop : ground;
    p->pos[2] = l->pos[2] + FX_WIND_Z * 0.30f * age +
                0.10f * cosf(age * 1.9f + swirl);
    p->heading = l->heading + age * 1.1f;
    /* Spreading as they fall, and shrinking away over the last of their
       time. */
    size = l->scale * (0.7f + 0.5f * fxClamp01(age / 0.8f));
    if (age > FX_LEAF_LIFE - 0.6f) {
      size *= (FX_LEAF_LIFE - age) / 0.6f;
    }
    p->scale = size > 0.02f ? size : 0.02f;
  }

  for (i = 0; i < FX_DEBRIS; i++) {
    FxSpot *d = &es->debris[i];
    Scene3dPlacement *p;
    float age;
    if (!d->used) continue;
    age = es->clock - d->born;
    if (age >= FX_DEBRIS_LIFE) {
      d->used = false;
      continue;
    }
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_DEBRIS,
                (int)(age / FX_DEBRIS_LIFE * (float)SCENE3D_DEBRIS_STAGES),
                d->rgba);
    memcpy(p->pos, d->pos, sizeof(p->pos));
    p->heading = d->heading;
    p->scale = d->scale;
  }

  /* Dead pillboxes picked up: drawn dead, they fold down towards the
     tank's middle and sink under it. */
  for (i = 0; i < FX_PICKUPS; i++) {
    Scene3dPlacement *p;
    float age, t, ease;
    if (!es->pickup[i].used) continue;
    age = es->clock - es->pickup[i].born;
    if (age >= FX_PICKUP_TIME) {
      es->pickup[i].used = false;
      continue;
    }
    if (age < 0.0f) age = 0.0f;
    t = age / FX_PICKUP_TIME;
    ease = t * t * (3.0f - 2.0f * t);
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_PILL,
                SCENE3D_PILL_DAMAGE_MAX, es->pickup[i].rgba);
    p->pos[0] = es->pickup[i].x + (es->pickup[i].tx - es->pickup[i].x) * ease;
    p->pos[2] = es->pickup[i].z + (es->pickup[i].tz - es->pickup[i].z) * ease;
    p->pos[1] = es->pickup[i].y - 0.20f * t * t;
    p->scale = 1.0f - 0.85f * ease;
  }

  /* Pieces knocked off a pillbox's wall: tipping off it outwards and
     tumbling down beside it, lying a moment and sinking away. */
  for (i = 0; i < FX_CHUNKS; i++) {
    FxSpot *c = &es->chunk[i];
    Scene3dPlacement *p;
    float age, t, ground, ox, oz;
    if (!c->used) continue;
    age = es->clock - c->born;
    if (age >= FX_CHUNK_LIFE) {
      c->used = false;
      continue;
    }
    if (age < 0.0f) age = 0.0f;
    t = fxClamp01(age / FX_CHUNK_FALL);
    ox = sinf(c->heading);
    oz = -cosf(c->heading);
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_DEBRIS,
                SCENE3D_PILL_CHUNK, c->rgba);
    p->pos[0] = c->pos[0] + ox * 0.26f * t;
    p->pos[2] = c->pos[2] + oz * 0.26f * t;
    ground = fxHeightAt(es, heights, p->pos[0], p->pos[2]);
    /* Up a little off the wall and down beside it, faster as it goes. */
    p->pos[1] = c->pos[1] + (ground - c->pos[1]) * t * t +
                0.07f * sinf(t * 3.14159265f);
    if (p->pos[1] < ground) p->pos[1] = ground;
    p->heading = c->heading;
    /* Tipping over outwards, nose down, and a little to one side. */
    p->pitch = -1.9f * t;
    p->roll = ((c->param & 1) ? 0.5f : -0.5f) * t;
    p->scale = c->scale;
    if (age > FX_CHUNK_FALL + 0.4f) {
      p->pos[1] -= 0.10f * (age - FX_CHUNK_FALL - 0.4f) /
                   (FX_CHUNK_LIFE - FX_CHUNK_FALL - 0.4f);
    }
  }

  /* Parachutes that have come down: falling in behind the builder, lying
     on the ground a moment and sinking away. */
  for (i = 0; i < FX_CANOPIES; i++) {
    FxSpot *c = &es->canopy[i];
    Scene3dPlacement *p;
    float age;
    int stage;
    if (!c->used) continue;
    age = es->clock - c->born;
    if (age >= FX_CANOPY_LIFE) {
      c->used = false;
      continue;
    }
    if (age < 0.0f) age = 0.0f;
    stage = (int)(age / FX_CANOPY_FALL * (float)(SCENE3D_CANOPY_STAGES - 1) +
                  0.5f);
    if (stage > SCENE3D_CANOPY_STAGES - 1) stage = SCENE3D_CANOPY_STAGES - 1;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_DEBRIS,
                SCENE3D_CANOPY + stage, kScene3dColourPlain);
    memcpy(p->pos, c->pos, sizeof(p->pos));
    p->heading = c->heading;
    if (age > FX_CANOPY_FALL + FX_CANOPY_LIE) {
      p->pos[1] -= 0.06f * (age - FX_CANOPY_FALL - FX_CANOPY_LIE) /
                   (FX_CANOPY_LIFE - FX_CANOPY_FALL - FX_CANOPY_LIE);
    }
  }

  /* Craft that have set a builder down: hovering over him a moment, then
     rising away and fading. */
  for (i = 0; i < FX_LANDERS; i++) {
    FxSpot *c = &es->lander[i];
    Scene3dPlacement *p;
    float age, rise, part;
    int fade;
    if (!c->used) continue;
    age = es->clock - c->born;
    if (age >= FX_LANDER_LIFE) {
      c->used = false;
      continue;
    }
    if (age < 0.0f) age = 0.0f;
    rise = age > FX_LANDER_WAIT ? (age - FX_LANDER_WAIT) /
                                      (FX_LANDER_LIFE - FX_LANDER_WAIT)
                                : 0.0f;
    /* Faded by steps as it goes, solid while it waits. */
    part = rise * (float)SCENE3D_LANDER_FADES;
    fade = (int)part;
    if (fade > SCENE3D_LANDER_FADES - 1) fade = SCENE3D_LANDER_FADES - 1;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_BUILDER_CHUTE,
                SCENE3D_LANDER + fade, kScene3dColourPlain);
    memcpy(p->pos, c->pos, sizeof(p->pos));
    /* Slowly away and then faster, tipping a little as it goes. */
    p->pos[1] += FX_LANDER_RISE * rise * rise;
    p->heading = c->heading + 0.6f * rise * rise;
    p->pitch = 0.08f * rise;
  }

  for (i = 0; i < FX_SPARKS; i++) {
    FxSpot *k = &es->spark[i];
    Scene3dPlacement *p;
    float age;
    if (!k->used) continue;
    age = es->clock - k->born;
    if (age >= FX_SPARK_LIFE) {
      k->used = false;
      continue;
    }
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_SPARKS,
                (int)(age / FX_SPARK_LIFE * (float)SCENE3D_SPARK_STAGES),
                kScene3dColourPlain);
    memcpy(p->pos, k->pos, sizeof(p->pos));
    p->heading = k->heading;
  }

  for (i = 0; i < FX_SITES; i++) {
    fxDrawSite(es, &es->site[i], out, maxOut, &count, &spare, heights);
  }

  for (i = 0; i < FX_RIPPLES; i++) {
    FxSpot *r = &es->ripple[i];
    Scene3dPlacement *p;
    float age, life = r->life > 0.0f ? r->life : FX_RIPPLE_LIFE;
    if (!r->used) continue;
    age = es->clock - r->born;
    if (age >= life) {
      r->used = false;
      continue;
    }
    if (age < 0.0f) continue;
    {
      /* The ring spreads smoothly, quickly at first, by its scale, and fades
         by its model's stage. */
      float part = age / life;
      float spread = 1.0f - (1.0f - part) * (1.0f - part);
      p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_RIPPLE,
                  (int)(part * (float)SCENE3D_RIPPLE_STAGES) +
                      (r->param & SCENE3D_RIPPLE_GENTLE),
                  kScene3dColourPlain);
      memcpy(p->pos, r->pos, sizeof(p->pos));
      p->pos[1] += 0.006f;
      /* Turned its own way, so no two rings are quite alike. */
      p->heading = r->pos[0] * 7.13f + r->pos[2] * 3.71f + (float)i * 2.39f;
      p->scale = r->scale * (FX_RIPPLE_FROM + (1.0f - FX_RIPPLE_FROM) * spread);
    }
  }

  fxDrawSmoulders(es, om, heights, dt, out, maxOut, &count, &spare);
  fxDrawFlocks(es, out, maxOut, &count, &spare);
  if (effects) fxDrawAmbient(es, om, heights, out, maxOut, &count, &spare);

  for (i = 0; i < FX_PUFFS + FX_TRACK_PUFFS; i++) {
    FxPuff *f = &es->puff[i];
    Scene3dPlacement *p;
    float part, scale, clearing;
    if (!f->used) continue;
    f->age += dt;
    /* A damaged tank's smoke is not had with the fewest effects, even what
       was in the air when the effects went down; nor is a billow anywhere
       but with the full effects. */
    if (f->age >= f->life || (f->hurt && fxFewEffects(es)) ||
        (f->billow && !fxFull(es))) {
      f->used = false;
      continue;
    }
    f->pos[0] += f->drift[0] * dt;
    f->pos[1] += f->drift[1] * dt;
    f->pos[2] += f->drift[2] * dt;
    part = f->thin + (1.0f - f->thin) * (f->age / f->life);
    scale = f->scale;
    clearing = 0.0f;
    if (f->own && es->eyeKnown) {
      /* The player's own smoke, with the eye pulled in close behind the
         tank, is drawn further into its fading and smaller, so the view
         past it stays clear. It is measured from the tank, not the puff,
         so a puff drifting back towards the eye at the usual distance is
         not thinned. The billows of a badly hurt tank at ultra quality
         are thinned the same way. */
      float dx = es->eye[0] - es->selfPos[0];
      float dy = es->eye[1] - es->selfPos[1];
      float dz = es->eye[2] - es->selfPos[2];
      float cut = scene3dOwnSmokeCut(sqrtf(dx * dx + dy * dy + dz * dz),
                                     f->share);
      if (cut > 0.0f) {
        part += (1.0f - part) * cut;
        scale *= 1.0f - FX_OWN_SMOKE_SHRINK * cut;
      }
    }
    if ((f->own || f->ownGun) && es->eyeKnown && es->selfSeen) {
      /* Whatever of the player's own smoke, from damage or from the gun,
         lies over the ground the gun points along is cleared, at any
         distance of the eye (scene3dOwnSmokeAimCut). */
      float grown = f->billow ? 1.0f + f->grow * (1.0f - expf(-f->age / 0.7f))
                              : FX_PUFF_RADIUS;
      clearing = scene3dOwnSmokeAimCut(es->eye, es->selfPos, es->selfHeading,
                                       f->pos, scale * grown);
      part += (1.0f - part) * clearing;
    }
    if (f->billow) {
      /* Slowing to the wind's pace along the ground, growing quickly at
         first. */
      float keep = expf(-f->drag * dt), stage;
      f->drift[0] = FX_WIND_X * 0.12f + (f->drift[0] - FX_WIND_X * 0.12f) * keep;
      f->drift[2] = FX_WIND_Z * 0.12f + (f->drift[2] - FX_WIND_Z * 0.12f) * keep;
      if (clearing >= FX_CLEARED) continue;
      stage = part * (float)SCENE3D_BILLOW_STAGES;
      p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_PUFF,
                  SCENE3D_PUFF_BILLOW +
                      (stage >= (float)SCENE3D_BILLOW_STAGES
                           ? SCENE3D_BILLOW_STAGES - 1
                           : (int)stage),
                  f->rgba);
      memcpy(p->pos, f->pos, sizeof(p->pos));
      p->heading = f->heading;
      p->scale = scale * (1.0f + f->grow * (1.0f - expf(-f->age / 0.7f)));
      continue;
    }
    if (clearing >= FX_CLEARED) continue;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_PUFF,
                puffStage(part) +
                    (f->dust      ? SCENE3D_PUFF_DUST
                     : fxFull(es) ? SCENE3D_PUFF_SOFT
                                  : 0),
                f->rgba);
    memcpy(p->pos, f->pos, sizeof(p->pos));
    p->heading = f->heading;
    p->scale = scale;
  }

  if (om != NULL) {
    es->pillAge++;
    if (om != es->pillMap || om->generation != es->pillGeneration ||
        es->pillAge > 120) {
      fxFindPills(es, om);
      es->pillMap = om;
      es->pillGeneration = om->generation;
      es->pillAge = 0;
    }
    for (i = 0; i < es->pillCount; i++) {
      float cx = (float)es->pill[i].mx + 0.5f, cz = (float)es->pill[i].my + 0.5f;
      float ground = fxHeightAt(es, heights, cx, cz);
      float base = ground + 0.30f;
      bool dead = es->pill[i].armour == 0;
      /* No smoke with the pillbox smoke off; a few puffs climbing from it
         over and over; or a column. */
      int smoke = fxDetail(es)->pillSmoke;
      int puffs = smoke == SCENE3D_PILL_SMOKE_NONE ? 0 : dead ? 7 : 4;
      int unlike = es->pill[i].mx * 7 + es->pill[i].my * 13;
      int k;
      if (smoke >= SCENE3D_PILL_SMOKE_COLUMN) {
        /* A column of smoke: tall and black off one that burns, lower and
           thinner off one burnt out, and paler off one that only smokes. */
        bool burning = !dead && es->pill[i].armour <= FX_FIRE_ARMOUR;
        float at[3];
        at[0] = cx;
        at[1] = base;
        at[2] = cz;
        fxSmokeColumn(es, at, es->clock, 0.0f, true,
                      burning ? 8.0f : dead ? 3.0f : 3.5f,
                      burning ? 0.9f : dead ? 0.55f : 0.6f,
                      burning ? 12 : 6,
                      fxHash((uint32_t)es->pill[i].mx,
                             (uint32_t)es->pill[i].my, 77u),
                      burning || dead ? es->colours.kBlastSoot
                                      : es->colours.kPillSmoke,
                      out, maxOut,
                      &count, &spare);
        puffs = 0;
      }
      for (k = 0; k < puffs; k++) {
        /* Each puff climbs from the pillbox and starts again, the puffs of
           one pillbox evenly apart and no two pillboxes in step. */
        float start = (float)(unlike % 16) / 16.0f;
        float part = es->clock * 0.36f + start + (float)k / (float)puffs;
        Scene3dPlacement *p;
        part -= floorf(part);
        p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_PUFF,
                    puffStage(part) + (fxFull(es) ? SCENE3D_PUFF_SOFT : 0),
                    dead ? es->colours.kPillSmokeDead : es->colours.kPillSmoke);
        p->pos[0] = cx + 0.10f * sinf(part * 5.0f + (float)k) + 0.25f * part;
        p->pos[1] = base + 1.25f * part;
        p->pos[2] = cz + 0.08f * cosf(part * 4.0f + (float)k * 2.0f);
        p->heading = (float)k * 1.7f;
        if (fxFull(es)) {
          /* Leaning the way the wind blows, and spreading as it climbs. */
          p->pos[0] += FX_WIND_X * 0.45f * part * part - 0.25f * part;
          p->pos[2] += FX_WIND_Z * 0.45f * part * part;
          p->scale = 1.0f + 0.5f * part;
        }
      }
      if (!dead && es->pill[i].armour <= FX_FIRE_ARMOUR) {
        /* Badly damaged, it burns: two tongues of fire in what is left of
           its walls, each flickering in its own time. A dead one is burnt
           out, and only smokes. */
        for (k = 0; k < 2; k++) {
          Scene3dPlacement *p = fxPlace(
              out, maxOut, &count, &spare, SCENE3D_MODEL_FLAME,
              ((int)(es->clock * 10.0f) + unlike + k * 3) % SCENE3D_FLAME_STAGES +
                  (fxFull(es) ? SCENE3D_FLAME_FULL : 0),
              kScene3dColourPlain);
          p->pos[0] = cx + (k == 0 ? -0.12f : 0.14f);
          p->pos[1] = ground + 0.22f;
          p->pos[2] = cz + (k == 0 ? 0.08f : -0.10f);
          p->heading = (float)(unlike + k);
          p->scale = k == 0 ? 0.9f : 0.7f;
        }
      }
    }
  }
  fxNoteLights(es, out, count < maxOut ? count : maxOut, om, heights);
  fxNotePushes(es);
  fxBuildMarks(es);
  fxBuildWakes(es);
  return count;
}
