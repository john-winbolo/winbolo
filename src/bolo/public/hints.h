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
 *Name:          Hints
 *Filename:      hints.h
 *Purpose:
 *  The on-screen hints for a new player, as plain facts a
 *  view can draw: the ground each pillbox can reach, what the player's next shell would
 *  stop on, and where a wall or pillbox next to a pillbox
 *  would take its shots while the player shoots past.
 *
 *  Everything here is worked out from the game the client
 *  already holds: the pillboxes and bases as the client
 *  draws them, the ground, the rules and the player's own
 *  tank. Nothing is sent, and nothing the server withheld is
 *  read. A pillbox whose square the client knows it has left
 *  (PILL_SQUARE_MOVED) is not on the map as far as a hint is
 *  concerned.
 *
 *  A shell is walked with the engine's own helpers
 *  (shellSpawnPos, shellAdvance1Tick, shellLifeTicks) and
 *  stops in the engine's order: a live pillbox, then a base
 *  it can hit, then ground that stops shells. Tanks and
 *  builders are not looked at.
 *
 *  The views share one HintSet; only the drawing differs
 *  between them (src/gui/sdl3/hint_draw.h).
 *********************************************************/

#ifndef BOLO_HINTS_H
#define BOLO_HINTS_H

#include <stdbool.h>
#include <stdint.h>

#include "global.h"
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct GameSim;
struct ClientSim;
struct OverviewMap;

/* Which hints a build call works out. The rest of the set is left as the
 * caller had it, so a caller may refresh the costly one less often. */
#define HINT_PART_RINGS    0x01u
#define HINT_PART_SHOT     0x02u
#define HINT_PART_BLOCKERS 0x04u
#define HINT_PART_ALL      0x07u

/* How angry each pillbox is, as far as this client can tell. The server does
 * not send it, so it is worked out from what the player can see: every shell
 * that takes armour off a pillbox angers it by the rules' step, and it calms
 * down by the rules' clock. A pillbox angered by shots at a base near it, which
 * loses no armour, is not known of. All zero is a fresh one. */
typedef struct HintHeat {
    bool     known;
    uint32_t tick;                /* the server tick it was last brought up to */
    BYTE     armour[MAX_PILLS];
    BYTE     speed[MAX_PILLS];    /* ticks between shots; fewer is angrier */
    BYTE     coolDown[MAX_PILLS]; /* ticks until it calms by one */
} HintHeat;

/* What a hint needs to know about the player's own tank. */
typedef struct HintSelf {
    bool     alive;        /* a tank on the field; false draws nothing */
    WORLD    x, y;         /* the middle of the tank, world units */
    TURNTYPE angle;        /* the way the gun points, as the tank holds it */
    BYTE     sightLen;     /* the gunsight's length, in half squares */
    bool     onBoat;
    BYTE     player;       /* the player's own number */
    BYTE     carriedPills; /* pillboxes in the tank */
    BYTE     trees;        /* trees in the tank */
    BYTE     reloadTicks;  /* ticks between this tank's shots */
    const struct OverviewMap *seen; /* what the player can see now; a pillbox
                                       on a square out of sight has no ring,
                                       brings up no shot line, does not stop
                                       the line, and is given no blocker.
                                       NULL is everything in sight */
    const HintHeat *heat; /* how angry the pillboxes are; NULL is all calm */
} HintSelf;

/* The ground one pillbox reaches. Only a pillbox that shoots at the player,
 * that the player can see now and has driven up to (HINT_RING_FADE_START), has
 * one: never one of the player's side's own. */
typedef struct HintRing {
    float mapX, mapY;   /* the pillbox's middle, in map squares */
    float radius;       /* its reach, in map squares */
    BYTE  pill;         /* the pillbox's slot, from 0 */
    bool  inside;       /* the player's tank is inside it */
    float strength;     /* how strongly to draw it, above 0 and up to 1: it
                           comes up as the tank nears its edge */
    float anger;        /* 0 for a calm pillbox, 1 for one firing as fast as
                           the rules let it */
} HintRing;

/* What a shell stops on. */
typedef enum HintStop {
    HINT_STOP_RANGE = 0,    /* nothing: it runs out */
    HINT_STOP_ENEMY_PILL,   /* a pillbox that would shoot the player */
    HINT_STOP_OWN_PILL,     /* one of the player's side's pillboxes */
    HINT_STOP_ENEMY_BASE,
    HINT_STOP_OWN_BASE,     /* only a boat's shell stops on one */
    HINT_STOP_WALL,         /* a building, whole or damaged */
    HINT_STOP_TREES,
    HINT_STOP_BOAT,         /* a moored boat */
    HINT_STOP_GROUND,       /* the shore: a boat's shell stops on land */
    HINT_STOP_PLANNED       /* a square the caller asked to be treated as built on */
} HintStop;

/* The player's next shell. Not valid, and not drawn, while the gun points
 * at no pillbox (HINT_SHOT_SHOW_BRADIANS). */
typedef struct HintShot {
    bool     valid;
    float    fromX, fromY;  /* the tank's middle, in map squares */
    float    toX, toY;      /* where the shell ends */
    HintStop stop;
    BYTE     stopMX, stopMY; /* the square it stops on; unset for HINT_STOP_RANGE */
} HintShot;

/* What to put on a blocker square. */
typedef enum HintBuild {
    HINT_BUILD_NONE = 0,   /* cover is already standing there */
    HINT_BUILD_PILL,
    HINT_BUILD_WALL,
    HINT_BUILD_TWO_WALLS,  /* a wall, and the same square built on again when it is down */
    HINT_BUILD_NEED_TREES  /* a wall, once the tank has the trees for one */
} HintBuild;

/* One way to take a pillbox from behind cover. */
typedef struct HintBlocker {
    BYTE      targetMX, targetMY;  /* the pillbox to take */
    BYTE      blockMX, blockMY;    /* the square next to it to build on */
    BYTE      standMX, standMY;    /* the square to stop on and shoot from */
    float     standX, standY;      /* where in that square, in map squares: its middle
                                      unless only another point of it will do */
    float     aimX, aimY;          /* a point on the pillbox a shot from there reaches,
                                      once any trees on the way are shot down */
    HintBuild build;
} HintBlocker;

#define HINT_MAX_BLOCKERS 2

typedef struct HintSet {
    int         ringCount;
    HintRing    rings[MAX_PILLS];
    HintShot    shot;
    int         blockerCount;
    HintBlocker blockers[HINT_MAX_BLOCKERS];
    int         wallTrees;     /* what one wall costs, for HINT_BUILD_NEED_TREES;
                                  worked out with the blockers */
} HintSet;

/* A ring comes up as the tank drives towards it: nothing until the tank's
 * middle is this many map squares outside its edge, then stronger with every
 * step nearer, and whole from the second distance in. */
#define HINT_RING_FADE_START 4.0f
#define HINT_RING_FADE_FULL  1.0f

/* The shot line is drawn only while the gun points near a pillbox that a
 * shell could reach: any standing pillbox in sight, the player's own side's too,
 * since a shell stops on those as well.
 *
 * The angle is how far, in bradians, the pillbox's middle may lie to either
 * side of the gun: 16 is one of the tank's sixteen headings, 22.5 degrees.
 * The distance is how far past the longest shell (the rule gunsight_max) the
 * pillbox's middle may be, in world units: one square, so the line is up
 * just before the pillbox comes into reach and shows the shell falling
 * short. */
#define HINT_SHOT_SHOW_BRADIANS 16
#define HINT_SHOT_SHOW_EXTRA    256

/* A square to shoot from is at the full reach of the gun: its middle no
 * more than this many map squares nearer the pillbox's middle, or further
 * from it, than the longest shell flies. Squares are whole, so this takes
 * the ring of squares the full-reach circle passes through. */
#define HINT_STAND_RANGE_BAND 0.5f

/* How near the nearest hostile pillbox has to be for the blocker hint to
 * look at it: its own reach and this many world units more. */
#define HINT_BLOCKER_REACH_EXTRA 768

/* The least width, in bradians, of the run of gun angles that have to hit
 * the pillbox from a square before that square is offered to shoot from. */
#define HINT_AIM_RUN_MIN 3

/*********************************************************
 *NAME:          hintsBuild
 *PURPOSE:
 *  Works out the parts asked for into set. A part not
 *  asked for is left as it was. A dead tank empties every
 *  part asked for.
 *********************************************************/
void hintsBuild(struct GameSim *gs, const HintSelf *self, unsigned parts,
                HintSet *set);

/*********************************************************
 *NAME:          hintsWalkShot
 *PURPOSE:
 *  Walks one shell and says where and on what it stops.
 *  For a tank's shell, shooter is the player's number and
 *  len half the gunsight's length; for a pillbox's, shooter
 *  is NEUTRAL, len the rule pill_fire_length and firingPill
 *  the pillbox's slot, which is not tested against itself.
 *  firingPill is MAX_PILLS for none. viewer is the player
 *  whose side decides which pillboxes and bases are the
 *  enemy's. planned holds squares, as mx, my pairs, that
 *  stop the shell as if built on; plannedCount says how
 *  many.
 *********************************************************/
void hintsWalkShot(struct GameSim *gs, WORLD x, WORLD y, TURNTYPE angle,
                   float len, bool onBoat, BYTE shooter, BYTE viewer,
                   BYTE firingPill, const BYTE *planned, int plannedCount,
                   HintShot *out);

/*********************************************************
 *NAME:          hintsWallCover
 *PURPOSE:
 *  How many shells a new wall stops before it is rubble,
 *  which no longer stops one.
 *********************************************************/
int hintsWallCover(const struct GameSim *gs);

/*********************************************************
 *NAME:          hintsPillShotsBeforeDeath
 *PURPOSE:
 *  How many shells a calm pillbox with this armour fires
 *  while a tank that reloads every reloadTicks shoots it
 *  dead, each hit landing as it is fired. Every hit makes
 *  the pillbox fire faster by the rules' own step.
 *********************************************************/
int hintsPillShotsBeforeDeath(const struct GameSim *gs, BYTE armour,
                              BYTE reloadTicks);

/*********************************************************
 *NAME:          hintsHeatUpdate
 *PURPOSE:
 *  Brings heat up to the server tick given, from the
 *  armour the pillboxes have now. A fresh heat, or a tick
 *  before the last one, starts again: calm, or with
 *  startHeated at the speed each pillbox was loaded with.
 *********************************************************/
void hintsHeatUpdate(HintHeat *heat, const struct GameSim *gs, uint32_t tick,
                     bool startHeated);

/*********************************************************
 *NAME:          clientHintsBuild
 *PURPOSE:
 *  hintsBuild for the client's own tank, as the screen
 *  shows it. False, with the parts asked for emptied, when
 *  there is no game or no tank. heat is the caller's to
 *  keep from one call to the next, and is brought up to
 *  date first, tank or no tank.
 *********************************************************/
bool clientHintsBuild(struct ClientSim *cs, unsigned parts, HintHeat *heat,
                      HintSet *set);

#ifdef __cplusplus
}
#endif

#endif /* BOLO_HINTS_H */
