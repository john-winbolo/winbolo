/*
 * $Id$
 *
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
*Name:          Tank
*Filename:      tank.h 
*Author:        John Morrison
*Creation Date: 23/11/98
*Last Modified: 01/02/03
*Purpose:
*  Provides operations on your tank
*********************************************************/

#ifndef _TANK_H
#define _TANK_H


/* Includes */
#include "global.h"
#include "types.h"
#include "client_enums.h"
#include "bolo_map.h"
#include "bases.h"
#include "pillbox.h"
#include "starts.h"
#include "shells.h"

struct GameSim;

/* Defines */

/* Shift world co-ord 8 bits right to get map co-ord */
#define TANK_SHIFT_MAPSIZE 8
/* Shift world co-ord 12 bits right to get map co-ord */
#define TANK_SHIFT_PIXELSIZE 12

/* Shift things right 2 for readding to the world */
#define TANK_SHIFT_RIGHT2 4

/* There are 16 tank frames (or viewing angles the tank can take */
#define TANK_FRAMES 16

/* how many world coordinates to move per tank slide update */
#define TANK_SLIDE 32

/* Knockback slide: exponential decay parameters */
#define TANK_SLIDE_INITIAL_SPEED 26.0f  /* WU/tick initial knockback speed */
#define TANK_SLIDE_FRICTION      0.80f  /* velocity multiplier per tick */
#define TANK_SLIDE_STOP_THRESH   0.5f   /* stop sliding below this speed */

/* How many world coordinates to move per tank bump update */
#define TANK_BUMP 7
/* The number of times to update the tank slide, in ticks.
 * The actual number is this + 1 because it activates tank slide once right away */
#define TANK_BUMP_TICKS 7

#define TANK_DEATH_WAIT 255

/* Tank collision/hit-zone model.
 *
 * By default the tank is treated as a CIRCLE for both the shell hit-zone
 * and tank<->building collision:
 *   - Shell hit-zone: a shell counts as a hit when its centre is within
 *     TANK_HIT_RADIUS of the tank centre (a true distance test).
 *   - Building collision: the tank is resolved as a circle of radius
 *     TANK_HIT_RADIUS against the 256-WU solid tiles (circle-vs-AABB
 *     push-out + tangential wall slide).
 *
 * Define BOLO_LEGACY_SQUARE_COLLISION (compile time only — there is no
 * runtime toggle) to revert BOTH to the original Bolo behaviour: the
 * square `abs(dx) < 128 && abs(dy) < 128` hit-zone and the legacy
 * direction-dependent bounding-box grid-snap building nudge. */
/* #define BOLO_LEGACY_SQUARE_COLLISION */

/* Hit-circle radius in WORLD units. The map-square mid-radius
 * (MAP_SQUARE_MIDDLE) is 128 — a one-tile-diameter circle. This is set one
 * game unit tighter (1 gu = 16 wu, one original-Bolo pixel): 128 − 16 = 112,
 * shrinking the tank's hit zone slightly. The legacy square check used the
 * BOUNDING SQUARE of
 * this circle (256x256), so a shell grazing a corner counted as a hit even
 * though the tank doesn't physically occupy those corners; the circle rejects
 * those corner cases.
 *
 * This is the classic default of the tank_hit_radius rule, which is what
 * tank.c (tankIsTankHit / tankIsTankHitAtPosition and the circle building
 * resolver) and client_sim.c (predicted-shell visual-block sweep) read.
 * util.c's utilIsTankHit, used by pillbox aim prediction, is handed the
 * same number by its caller. */
#define TANK_HIT_RADIUS         112   /* one-tile mid-radius (128) − 16 wu (1 game unit) */
#define TANK_HIT_RADIUS_SQUARED (TANK_HIT_RADIUS * TANK_HIT_RADIUS)

/* "A shell came near me" ring, used ONLY to sub-classify a drowning as
 * forced or unforced (DEATH_CAUSE_DROWNED_UNFORCED).  Nothing in the sim
 * branches on it.
 *
 * The radius is the brain's own near-shell notion: GoalHunter's
 * SWERVE_SHELL_NEAR_WU (brains/GoalHunter/constants.lua:724) is 400 world
 * units — 400/256 = 1.56 tiles, i.e. a bit over three tank hit radii
 * (TANK_HIT_RADIUS 112).  That is the distance at which the brain already
 * considers a shell close enough to swerve for, so a drowning with no shell
 * inside it is a drowning the brain itself would not have called "under
 * fire".
 *
 * The memory is one second.  shellsUpdate runs once per GAME tick
 * (server_sim_tick.c gates the world systems on sim->tick % 2 == 0, and
 * sim->tick advances every GAME_TICK_LENGTH = 10 ms), so game ticks are the
 * 20 ms frames the brain thinks on: GAME_NUMGAMETICKS_SEC = 50 of them per
 * second.  Fits a BYTE. */
#define TANK_SHELL_NEAR_WU            400
#define TANK_SHELL_NEAR_WU_SQUARED    (TANK_SHELL_NEAR_WU * TANK_SHELL_NEAR_WU)
#define TANK_SHELL_NEAR_MEMORY_FRAMES 50

/*
Wharf-Rat explains Acceleration

<wharf-rat> every other tick
<wharf-rat> the speed is either incremented or decremented by one
<wharf-rat> min of zero, max terrain dependent
<Min210> so in one second, its reduced or increased 25 times
<wharf-rat> yeah
<Min210> how did you find that out?
<wharf-rat> the problem is, i'm not sure what the speed units are
<wharf-rat> don't ask how, heh
<Min210> oh, those are world-coordinates
<Min210> speeds are given in world coord's per tick
<wharf-rat> max is 64?
* Min210 looks
<Min210> the doc's say the max is 16
<wharf-rat> oh, the units might be world * 4 then
<Min210> The speed of a bullet is 32 World units per tick. The top speed of a tank on a boat is 16 World units per tick.
<Min210> the max you found was 64?
<wharf-rat> yes
<Min210> ok
<Min210> I'll keep that in mind
<wharf-rat> so its really 0.25 worlds every other tick

we can get away with no using every other tick becuase we're not using a max of 64, so, this code below seems to work.
I made autoslowdown and keyslowdown the same, becuase they should be the same, the rest seems to behave similiarly to macbolo
based on my testing.
*/
/* The acceleration and deceleration rates of the tank */
#define TANK_ACCELERATE_RATE 0.25
#define TANK_TERRAIN_DECEL_RATE 0.25
/* The slow down button pressed rate */
#define TANK_SLOWKEY_RATE 0.25
/* Autoslowdown deceleration cosntant */
#define TANK_AUTOSLOW_SPEED ((float) (0.25))

/* The four points of the compass in terms of tank BRadians */
#define TANK_NORTH 0
#define TANK_EAST 64
#define TANK_SOUTH 128
#define TANK_WEST 192

/* This following value is the amount to subtract */
#define TANK_SUBTRACT 128
/* Was 128 */

/* The square to test to see if the tank is hit */
#define TANK_SUBTRACT_SHELL_HIT_X1 144
#define TANK_SUBTRACT_SHELL_HIT_X2 128
#define TANK_SUBTRACT_SHELL_HIT_Y 128

/* Minimum and maximuns lengths for the gunsight (in halve map squares) */
#define GUNSIGHT_MIN 2
#define GUNSIGHT_MAX 14

/* It takes 13 game ticks for the tank to reload */
#define TANK_RELOAD_TIME 13

/* Game ticks the `justFired` flag stays non-zero after firing a shell.
   Used by pillbox targeting (pillbox.c pillsUpdate) to defeat the tree-hide
   exemption — a tank that just fired from inside trees is still visible
   to pillboxes for this many ticks.

   Minimum value of 101 derived from the pill's reload cycle:
     - Tick T:    tank fires, pill enters outer block, justSeen=FALSE → sets
                  justSeen=TRUE and reload=0 (no shot yet).
     - Tick T+1..T+99: pill reload climbs from 1 to 99 (outer block skipped).
     - Tick T+100: pill reload reaches 100 (= PILLBOX_ATTACK_NORMAL = speed).
                  Outer block re-enters. Needs target visible again.
                  With JUST_FIRED_TICKS=100, justFired hits 0 exactly here →
                  pill skips → justSeen reset → no retaliation.
                  101 leaves justFired=1 on T+100, so pill sees target,
                  justSeen=TRUE → FIRE. */
#define JUST_FIRED_TICKS 101

/* Time it takes for the tank to lose some stuff in water */
#define TANK_WATER_TIME 15

/* Shells + mines must be greater then 20 for a big explosion */
#define TANK_BIG_EXPLOSION_THRESHOLD 20

/* Normal mine damage; a fatal hit is reduced to two-thirds in tankMineDamage. */
#define MINE_DAMAGE 15

/* How far from a mine's centre, on each axis in world units, a tank is
   still hurt by it. Mac Bolo: less than one map square. Replaces the two
   MINE_DAMAGE_DISTANCE_* constants, which nothing read - the test was a
   bare 256 in tankMineDamage. */
#define MINE_DAMAGE_RANGE 256

/* What a fatal mine hit is divided down by. Mac Bolo: three hits unless
   fatal, then two, so a blow bigger than the armour left has a third of
   itself taken off. One leaves a fatal hit at full strength. */
#define MINE_FATAL_DIVISOR 3

/* What a tank loses to the water each time it has been wading for
   TANK_WATER_TIME. */
#define TANK_WATER_LOSS_SHELLS 1
#define TANK_WATER_LOSS_MINES 1

/* Tank slows down a speed unit if it hits a wall */
#define TANK_WALL_SLOW_DOWN 1

/* Wall tangent slip factor when a wall blocks movement:
   0 = Bolo 1.17 projection (oblique hits keep only the along-wall component),
   1 = frictionless glide at full speed along the wall */
#define TANK_WALL_GLIDE 0.0f

/* Amount to move for checking */
#define TANK_MOVE_BOAT_SUB 64
#define TANK_MOVE_LAND_SUB 128 /* 96 */

/* Minimum distance for seeing tank in trees = 3 map squares or 768 world co-ords */
#define MIN_TREEHIDE_DIST 768

/* Macros to make life easier */

#define IsEmpty(list) ((list) ==NULL)
#define NonEmpty(list) (!IsEmpty(list))
#define TankPillsTail(list) ((list)->next);

/* Typedefs */

/* Bump information bitflags */
typedef unsigned long BumpInfo;

enum {
    BumpInfo_None       = 0,
    BumpInfo_Boat       = 1,
    BumpInfo_Shore      = 2,
    BumpInfo_SolidWall  = 4
};

/* Tank bounding box insets (pixels from edge of 16x16 sprite) */
/* Multiply by 0x10 to convert to WORLD units */
typedef struct {
    BYTE top;
    BYTE left;
    BYTE bottom;
    BYTE right;
} TankBoundingBox;

/* Collision constants */
#define TANK_COLLISION_DISTANCE   256    /* Tank-to-tank overlap distance (1 map square in WORLD units) */
#define TANK_NUDGE_THRESHOLD      96     /* X vs Y axis nudge priority threshold in WORLD units */
#define TANK_NUDGE_AMOUNT         16     /* Nudge step size: 1 pixel in WORLD units */
#define TANK_GRID_MASK            0xFFF0 /* Bitmask: round down to pixel boundary */
#define TANK_GRID_LOW_MASK        0x000F /* Bitmask: sub-pixel bits (round up via OR) */
#define TANK_MIN_MOVE_SPEED       6      /* Minimum residual speed before movement occurs */
#define TANK_MAX_NUDGE_ITERATIONS 5      /* Max building nudge correction passes per tick */
#define TANK_BUMP_DECAY_SHIFT     2      /* Bump decay rate: >>2 = 25% reduction per tick */
#define TANK_SLIDE_MAC            0      /* 0 the WinBolo shell push, 1 the Mac Bolo one */
#define TANK_SLIDE_ARMOUR_BONUS   32     /* Extra Mac Bolo push step at zero armour */
#define TANK_PILL_PICKUP_INSET    16     /* Pill-pickup reach from tank centre in WORLD units (16 = 1 pixel tolerance past the centre tile) */

typedef enum {
  TH_MISSED,     /* Tank has been missed */
  TH_HIT,        /* Tank has been hit but not killed */
  TH_KILL_SMALL, /* The tank has been hit, killed and isn't carrying a lot of stuff so a small explosion */
  TH_KILL_BIG    /* The tank has been hit, killed and is carrying a lot of stuff so a big explosion */
} tankHit;




/* Prototypes */

/*********************************************************
*NAME:          tankCreate
*AUTHOR:        John Morrison
*CREATION DATE: 23/11/98
*LAST MODIFIED: 2/2/99
*PURPOSE:
*  Creates a new tank and sets its armour/mines etc. level
*  to the arguments. New tanks always start with full armour
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  sts    - Pointer to player starts structure
*********************************************************/
void tankCreate(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 23/11/98
*LAST MODIFIED: 20/6/00
*PURPOSE:
*  Destroys and frees the memory for the tank
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*  mp    - Pointer to the map structure
*  pb    - Pointer to the pillbox structure
*  bs    - Pointer to the bases structure
*********************************************************/
void tankDestroy(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankGetAngle
*AUTHOR:        John Morrison
*CREATION DATE: 30/8/98
*LAST MODIFIED: 30/8/98
*PURPOSE:
*  Returns the tanks actual angle
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
TURNTYPE tankGetAngle(tank *value);

/*********************************************************
*NAME:          tankGetDir
*AUTHOR:        John Morrison
*CREATION DATE: 23/11/98
*LAST MODIFIED: 23/11/98
*PURPOSE:
*  Returns the tank direction (16 frames)
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetDir(tank *value);

/*********************************************************
*NAME:          tankGet256Dir
*AUTHOR:        John Morrison
*CREATION DATE: 23/11/98
*LAST MODIFIED:  29/4/00
*PURPOSE:
*  Returns the tank direction 0-255
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGet256Dir(tank *value);

/*********************************************************
*NAME:          tankUpdate
*AUTHOR:        John Morrison
*CREATION DATE: 23/11/98
*LAST MODIFIED: 4/1/00
*PURPOSE:
*  The timer has passed. Update the location and reload
*  if required.
*
*ARGUMENTS:
*  value      - Pointer to the tank structure
*  mp         - Pointer to the map structure
*  bs         - Pointer to the bases structure
*  pb         - Pointer to the pillboxes structure
*  shs        - Pointer to the shells structure
*  sts        - Pointer to the starts structure
*  tb         - Whether the left/right/forward etc keys
*               is being held down
*  tankShoot  - Is the fire button down
*  inBrain    - TRUE if a brain is running
*               (Ignore autoslowdown)
*********************************************************/
void tankUpdate(struct GameSim *sim, tank *value, tankButton tb, bool tankShoot, bool inBrain);

/*********************************************************
*NAME:          tankKillNow
*PURPOSE:
*  Kills the tank where it stands: the tankKill callback,
*  the pills it was carrying spilled, armour emptied and
*  the wait before it comes back started. What every death
*  has in common, shared by the drowning path and by a
*  death ordered from outside the sim. The caller records
*  the cause and plays any sound the death deserves.
*
*ARGUMENTS:
*  sim    - The game the tank belongs to
*  value  - Pointer to the tank structure
*  killer - Slot credited with the kill; a death nobody
*           caused names the dying tank's own slot
*  cause  - A LAST_DEATH_BY_* value
*********************************************************/
void tankKillNow(struct GameSim *sim, tank *value, BYTE killer, BYTE cause);

/*********************************************************
*NAME:          tankIsMoving
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
*  Returns whether the tank is in motion or not
*
*ARGUMENTS:
*  value      - Pointer to the tank structure
*********************************************************/
bool tankIsMoving(tank *value);

/*********************************************************
*NAME:          tankGetDir
*AUTHOR:        John Morrison
*CREATION DATE: 23/11/98
*LAST MODIFIED: 23/11/98
*PURPOSE:
*  Returns the tanks armour
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetArmour(tank *value);

/*********************************************************
*NAME:          tankIsDestroyed
*PURPOSE:
*  Returns whether the tank has been destroyed.
*
*  Ask this rather than comparing armour against
*  tank_full_armour: a live tank can sit at zero armour,
*  so the armour value alone cannot tell the two apart.
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
bool tankIsDestroyed(tank *value);

/*********************************************************
*NAME:          tankSetDestroyed
*PURPOSE:
*  Sets or clears the tank's destroyed state.
*
*ARGUMENTS:
*  value     - Pointer to the tank structure
*  destroyed - TRUE if the tank has been destroyed
*********************************************************/
void tankSetDestroyed(tank *value, bool destroyed);

/*********************************************************
*NAME:          tankGetScreenMX
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns the tanks X Co-ord on the map for screen
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetScreenMX(tank *value);

/*********************************************************
*NAME:          tankGetScreenPX
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns the tanks x pixel offset for screen
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetScreenPX(tank *value);

/*********************************************************
*NAME:          tankGetScreenMY
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns the tanks y Co-ord on the map for screen
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetScreenMY(tank *value);

/*********************************************************
*NAME:          tankGetScreenPY
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns the tanks y pixel offset For screen
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetScreenPY(tank *value);

/*********************************************************
*NAME:          tankGetMX
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns whether the tanks X Co-ord on the map
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetMX(tank *value);

/*********************************************************
*NAME:          tankGetPX
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns whether the tanks x pixel offset
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetPX(tank *value);

/*********************************************************
*NAME:          tankGetMY
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns whether the tanks y Co-ord on the map
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetMY(tank *value);

/*********************************************************
*NAME:          tankGetPY
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 24/11/98
*PURPOSE:
* Returns whether the tanks y pixel offset
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetPY(tank *value);

/*********************************************************
*NAME:          tankGetStats
*AUTHOR:        John Morrison
*CREATION DATE: 22/12/98
*LAST MODIFIED: 22/12/98
*PURPOSE:
*  Returns the tank shells, mines, armour and trees
*
*ARGUMENTS:
*  value        - Pointer to the tank structure
*  shellsAmount - Pointer to hold number of shells
*  minesAmount  - Pointer to hold number of mines
*  armourAmount - Pointer to hold amount of armour
*  treesAmount  - Pointer to hold amount of trees
*********************************************************/
void tankGetStats(tank *value, BYTE *shellsAmount, BYTE *minesAmount, BYTE *armourAmount, BYTE *treesAmount);

/*********************************************************
*NAME:          tankGetStats
*AUTHOR:        John Morrison
*CREATION DATE: 22/12/98
*LAST MODIFIED: 22/12/98
*PURPOSE:
*  Returns the tank shells, mines, armour and trees
*
*ARGUMENTS:
*  value        - Pointer to the tank structure
*  shellsAmount - Number of shells
*  minesAmount  - Number of mines
*  armourAmount - Amount of armour
*  treesAmount  - Amount of trees
*********************************************************/
void tankSetStats(tank *value, BYTE shellsAmount, BYTE minesAmount, BYTE armourAmount, BYTE treesAmount);

/*********************************************************
*NAME:          tankIsGunsightShow
*AUTHOR:        John Morrison
*CREATION DATE: 24/12/98
*LAST MODIFIED: 24/12/98
*PURPOSE:
*  Returns whether the gunsight is visible or not
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*********************************************************/
bool tankIsGunsightShow(tank *value);

/*********************************************************
*NAME:          tankGetGunsight
*AUTHOR:        John Morrison
*CREATION DATE: 24/12/98
*LAST MODIFIED: 24/12/98
*PURPOSE:
*  Returns the Map and Pixel co-ordinates for the tanks
*  gunsight.
*
*ARGUMENTS:
*  sim    - The game whose shell rules the flight comes from
*  value  - Pointer to the tank structure
*  xMap   - Pointer to hold Map X Co-ord
*  yMap   - Pointer to hold Map X Co-ord
*  xPixel - Pointer to hold X Pixel
*  yPixel - Pointer to hold Y Pixel
*********************************************************/
void tankGetGunsight(struct GameSim *sim, tank *value, BYTE *xMap, BYTE *yMap, BYTE *xPixel, BYTE *yPixel);

/*********************************************************
*NAME:          tankGetGunsightAt
*PURPOSE:
*  Like tankGetGunsight, but computes the crosshair from the
*  supplied pose (world position + angle) instead of the
*  tank's own. RENDER ONLY (render-error smoothing).
*
*ARGUMENTS:
*  sim    - The game whose shell rules the flight comes from
*  value  - Pointer to the tank structure
*  posX   - World X to compute the crosshair from
*  posY   - World Y to compute the crosshair from
*  angle  - Aim angle (bradians)
*  xMap   - Pointer to hold Map X Co-ord
*  yMap   - Pointer to hold Map Y Co-ord
*  xPixel - Pointer to hold X Pixel
*  yPixel - Pointer to hold Y Pixel
*********************************************************/
void tankGetGunsightAt(struct GameSim *sim, tank *value, WORLD posX, WORLD posY, TURNTYPE angle,
                       BYTE *xMap, BYTE *yMap, BYTE *xPixel, BYTE *yPixel);

/*********************************************************
*NAME:          tankGunsightIncrease
*AUTHOR:        John Morrison
*CREATION DATE: 24/12/98
*LAST MODIFIED: 24/12/98
*PURPOSE:
*  Adds a map unit on to the tank gunsight range
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*********************************************************/
void tankGunsightIncrease(struct ClientSim *cs, struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankGunsightDecrease
*AUTHOR:        John Morrison
*CREATION DATE: 24/12/98
*LAST MODIFIED: 24/12/98
*PURPOSE:
*  Adds a map unit on to the tank gunsight range
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*********************************************************/
void tankGunsightDecrease(struct ClientSim *cs, struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankSetGunsight
*AUTHOR:        John Morrison
*CREATION DATE: 24/12/98
*LAST MODIFIED: 24/12/98
*PURPOSE:
*  Sets the gunsight on or off
*
*ARGUMENTS:
*  sim    - The game whose gunsight range the reset uses
*  value  - Pointer to the tank structure
*  shown  - if TRUE then gunsight shown
*********************************************************/
void tankSetGunsight(struct GameSim *sim, tank *value, bool shown);

/*********************************************************
*NAME:          tankGetWorld
*AUTHOR:        John Morrison
*CREATION DATE: 26/12/98
*LAST MODIFIED: 26/12/98
*PURPOSE:
*  Sets the gunsight on or off
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  x      - Pointer to hold X co-ord
*  y      - Pointer to hold Y co-ord
*********************************************************/
void tankGetWorld(tank *value, WORLD *x, WORLD *y);

/*********************************************************
*NAME:          tankSetWorld
*AUTHOR:        John Morrison
*CREATION DATE: 27/2/99
*LAST MODIFIED:  7/1/00
*PURPOSE:
*  Sets the tanks world co-ordinates and angle
*
*ARGUMENTS:
*  value        - Pointer to the tank structure
*  x            - X co-ord
*  y            - Y co-ord
*  angle        - Angle to set to
*  setResources - TRUE if we should call gameTypeGetItems
*                 to fuel up the tank
*********************************************************/
void tankSetWorld(struct GameSim *sim, tank *value, WORLD x, WORLD y, TURNTYPE angle, bool setResources);

/*********************************************************
*NAME:          tankIsTankHit
*AUTHOR:        John Morrison
*CREATION DATE: 30/12/98
*LAST MODIFIED: 29/7/00
*PURPOSE:
*  Returns whether the tank has been hit or not, if it
*  it is killed etc.
*  Also updates its location if hit but not dead.
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the bases structure
*  x      - X co-ord of shell
*  y      - Y co-ord of shell
*  angle  - The direction the shell came from
*  owner  - Shells owner
*  pill   - The pill index of the pillbox that fired it,
*           DMG_NO_PILL for a tank's shell
*********************************************************/
tankHit tankIsTankHit(struct GameSim *sim, tank *value, WORLD x, WORLD y, TURNTYPE angle, BYTE owner, BYTE pill);

/*********************************************************
*NAME:          tankIsTankHitAtPosition
*PURPOSE:
*  Like tankIsTankHit but checks collision against the
*  supplied tankX/tankY instead of the tank's current
*  position. Used for lag-compensated (rewound) hits.
*  Damage/knockback still applies at the tank's real pos.
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  tankX  - Rewound X position to check against
*  tankY  - Rewound Y position to check against
*  shellX - X co-ord of shell
*  shellY - Y co-ord of shell
*  angle  - The direction the shell came from
*  owner  - Shells owner
*  pill   - The pill index of the pillbox that fired it,
*           DMG_NO_PILL for a tank's shell
*********************************************************/
tankHit tankIsTankHitAtPosition(struct GameSim *sim, tank *value,
                                 WORLD tankX, WORLD tankY,
                                 WORLD shellX, WORLD shellY,
                                 TURNTYPE angle, BYTE owner, BYTE pill);

/*********************************************************
*NAME:          tankShellInHitZone
*PURPOSE:
*  Whether a shell at shellX, shellY lands on this tank if
*  the tank stood at tankX, tankY: inside the hit zone and
*  the tank alive. The test the two above make before they
*  deal any damage, asked on its own.
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  tankX  - Tank X position to check against
*  tankY  - Tank Y position to check against
*  shellX - X co-ord of shell
*  shellY - Y co-ord of shell
*********************************************************/
bool tankShellInHitZone(struct GameSim *sim, tank *value, WORLD tankX,
                        WORLD tankY, WORLD shellX, WORLD shellY);

/*********************************************************
*NAME:          tankNetTankHit
*AUTHOR:        John Morrison
*CREATION DATE: 30/12/98
*LAST MODIFIED: 15/1/99
*PURPOSE:
*  A player across the network has hit us. Update things as
*  required,
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pills structure
*  bs     - Pointer to the bases structure
*  angle  - The direction the shell came from
*  owner  - Who fired the shell
*********************************************************/
void tankNetTankHit(struct GameSim *sim, tank *value, TURNTYPE angle, BYTE owner);

/*********************************************************
*NAME:          tankGetSpeed
*AUTHOR:        John Morrison
*CREATION DATE: 31/12/98
*LAST MODIFIED: 31/12/98
*PURPOSE:
*  Returns the tank speed
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetSpeed(tank *value);

/*********************************************************
*NAME:          tankGetActualSpeed
*AUTHOR:        John Morrison
*CREATION DATE: 31/8/99
*LAST MODIFIED: 31/8/99
*PURPOSE:
*  Returns the actual tank speed
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
SPEEDTYPE tankGetActualSpeed(tank *value);

/*********************************************************
*NAME:          tankGetTravelAngel
*AUTHOR:        John Morrison
*CREATION DATE: 31/12/98
*LAST MODIFIED: 31/12/98
*PURPOSE:
*  Returns the tank direction (16 frames)
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetTravelAngel(tank *value);

/*********************************************************
*NAME:          tankGetTravelHeading
*PURPOSE:
*  Returns the heading in bradians the tank drives along:
*  the nearest of the 16 directions to its facing, as
*  tankGetTravelAngel gives it, or with tank_free_steering
*  on its exact facing, cut to the 256ths of a bradian a
*  snapshot carries.
*
*ARGUMENTS:
*  sim   - The game the tank is in
*  value - Pointer to the tank structure
*********************************************************/
TURNTYPE tankGetTravelHeading(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankInWater
*AUTHOR:        John Morrison
*CREATION DATE: 4/1/99
*LAST MODIFIED: 4/1/99
*PURPOSE:
*  The tank is in water. Reduce ammo and mines count.
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*********************************************************/
void tankInWater(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankGetFrame
*AUTHOR:        John Morrison
*CREATION DATE: 6/1/99
*LAST MODIFIED: 6/1/99
*PURPOSE:
*  Returns the tank frame to draw (16 frames)
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetFrame(tank *value);

/*********************************************************
*NAME:          tankGetFrameAt
*PURPOSE:
*  Like tankGetFrame, but derives the sprite direction from
*  the supplied angle instead of the tank's own. RENDER ONLY
*  (render-error smoothing).
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*  angle - Angle (bradians) to derive the sprite frame from
*********************************************************/
BYTE tankGetFrameAt(tank *value, TURNTYPE angle);

/*********************************************************
*NAME:          tankGetFrame
*AUTHOR:        John Morrison
*CREATION DATE: 7/1/99
*LAST MODIFIED: 7/1/99
*PURPOSE:
*  The tank has died. Reinit its location and increment
*  the death count
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*  sts   - Pointer to the starts structure
*********************************************************/
void tankDeath(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankGetKillsDeaths
*AUTHOR:        John Morrison
*CREATION DATE: 6/1/99
*LAST MODIFIED: 6/1/99
*PURPOSE:
*  Returns the number of kills and deaths the tank has had
*  into the passed pointers
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  kills  - Pointer to hold the number of kills
*  deaths - Pointer to hold the number of deaths
*********************************************************/
void tankGetKillsDeaths(tank *value, int *kills, int *deaths);

/*********************************************************
*NAME:          tankAddArmour
*AUTHOR:        John Morrison
*CREATION DATE: 11/1/99
*LAST MODIFIED: 11/1/99
*PURPOSE:
*  Adds the amount of armour specified to the tank
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  amount - Amount to add
*********************************************************/
void tankAddArmour(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankAddShells
*AUTHOR:        John Morrison
*CREATION DATE: 11/1/99
*LAST MODIFIED: 11/1/99
*PURPOSE:
*  Adds the amount of shells specified to the tank
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  amount - Amount to add
*********************************************************/
void tankAddShells(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankAddMines
*AUTHOR:        John Morrison
*CREATION DATE: 11/1/99
*LAST MODIFIED: 11/1/99
*PURPOSE:
*  Adds the amount of mines specified to the tank
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  amount - Amount to add
*********************************************************/
void tankAddMines(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankTurn
*AUTHOR:        John Morrison
*CREATION DATE: 13/1/99
*LAST MODIFIED: 13/1/99
*PURPOSE:
*  Function called to update the tanks facing angle
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the bases structure
*  bmx    - X Map Position
*  bmy    - Y Map position
*  tb     - The tank buttons being pressed
*********************************************************/
void tankTurn(struct GameSim *sim, tank *value, BYTE bmx, BYTE bmy, tankButton tb);

void tankMovement(struct GameSim *sim, tank *value, BYTE bmx, BYTE bmy, tankButton tb);

/*********************************************************
*NAME:          tankAccel
*AUTHOR:        John Morrison
*CREATION DATE: 13/1/99
*LAST MODIFIED: 13/1/99
*PURPOSE:
* Apply accleration or decalleration as required
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the bases structure
*  bmx    - X Map Position
*  bmy    - Y Map position
*  tb     - The tank buttons being pressed
*********************************************************/
void tankAccel(struct GameSim *sim, tank *value, BYTE bmx, BYTE bmy, tankButton tb);

/*********************************************************
*NAME:          tankCheckPillCapture
*AUTHOR:        John Morrison
*CREATION DATE: 15/1/99
*LAST MODIFIED: 15/1/99
*PURPOSE:
* Function checks for pillbox captures. If it does capture
* one then it updates everything.
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  pb     - Pointer to the pillbox structure
*********************************************************/
void tankCheckPillCapture(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankDropPills
*AUTHOR:        John Morrison
*CREATION DATE: 16/1/99
*LAST MODIFIED: 12/10/26
*PURPOSE:
* Drops all the pillboxes around the tank's current
* location. Called when tank dies. Searches the tank's
* square, then square rings of growing radius, each
* starting due north of the tank and going clockwise, as
* Mac Bolo does.
*
*ARGUMENTS:
*  sim    - The game the tank belongs to
*  value  - Pointer to the tank structure
*********************************************************/
void tankDropPills(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankTakePill
*PURPOSE:
*  Puts one pillbox into a tank: marks it carried, records
*  the pickup, adds it to the carry list and moves the
*  ownership across. Shared by the drive-over capture and
*  by a pill handed to a tank from outside the sim; the
*  caller decides whether the pill may be taken.
*
*ARGUMENTS:
*  sim     - The game the tank belongs to
*  value   - Pointer to the tank structure
*  pillNum - The pillbox number, counted from 1
*********************************************************/
void tankTakePill(struct GameSim *sim, tank *value, BYTE pillNum);

/*********************************************************
*NAME:          tankDropPillAt
*PURPOSE:
*  Drops one carried pillbox on a named map square and
*  takes it off the tank's carry list. Returns FALSE and
*  changes nothing when the square will not hold a pill,
*  so a caller laying several out can try the next square.
*  The pill lands dead, owned by the tank that carried it.
*
*ARGUMENTS:
*  sim     - The game the tank belongs to
*  value   - Pointer to the tank structure
*  pillNum - The pillbox number, counted from 1
*  mx      - X map square to drop it on
*  my      - Y map square to drop it on
*********************************************************/
bool tankDropPillAt(struct GameSim *sim, tank *value, BYTE pillNum, BYTE mx, BYTE my);

/*********************************************************
*NAME:          tankIsOnBoat
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 17/1/99
*PURPOSE:
* Returns wether the tank is on a boat or not
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*********************************************************/
bool tankIsOnBoat(tank *value);

/*********************************************************
*NAME:          tankGetLgmTrees
*AUTHOR:        John Morrison
*CREATION DATE: 17/01/99
*LAST MODIFIED: 01/02/03
*PURPOSE:
* Returns whether the amount of trees request is availble
* if it is then it subtracts the amount then updates the
* display
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  amount  - Amount of trees requested
*  perform - If perform is FALSE then only test if this
*            will work. Don't actually deduct
*********************************************************/
bool tankGetLgmTrees(struct GameSim *sim, tank *value, BYTE amount, bool perform);

/*********************************************************
*NAME:          tankGiveTrees
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 17/1/99
*PURPOSE:
* Adds the amount given in the amount to the tanks stocks
* and updates the display
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  amount - Amount of trees to add
*********************************************************/
void tankGiveTrees(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankGetLgmMines
*AUTHOR:        John Morrison
*CREATION DATE: 17/01/99
*LAST MODIFIED: 01/02/03
*PURPOSE:
* Returns whether the amount of mines request is availble
* if it is then it subtracts the amount then updates the
* display
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  amount  - Amount of mines requested
*  perform - If perform is FALSE then only test if this
*            will work. Don't actually deduct
*********************************************************/
bool tankGetLgmMines(struct GameSim *sim, tank *value, BYTE amount, bool perform);

/*********************************************************
*NAME:          tankGiveMines
*AUTHOR:        John Morrison
*CREATION DATE: 17/01/99
*LAST MODIFIED: 17/01/99
*PURPOSE:
* Adds the amount given in the amount to the tanks stocks
* and updates the displat
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  amount  - Amount of mines to add
*********************************************************/
void tankGiveMines(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankPeekCarriedPill
*PURPOSE:
* Which pillbox a place-pill order would put down: the
* first one on the carry list, read without taking it.
* Returns FALSE and leaves pillNum alone when the tank is
* carrying none.
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  pillNum - Pointer to hold the pillbox number
*********************************************************/
bool tankPeekCarriedPill(tank *value, BYTE *pillNum);

/*********************************************************
*NAME:          tankGetCarriedPill
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 01/02/03
*PURPOSE:
* Gets the first available carried tree. If none are
* avaiable it returns FALSE
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  pillNum - Pointer to hold the pillbox number
*  perform - If perform is FALSE then only test if this
*            will work. Don't actually deduct
*********************************************************/
bool tankGetCarriedPill(tank *value, BYTE *pillNum, bool perform);

/*********************************************************
*NAME:          tankPutCarriedPill
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 17/1/99
*PURPOSE:
* Puts a pillbox in the tank (Comes from LGM)
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  pillNum - The pillbox number to add
*********************************************************/
void tankPutCarriedPill(tank *value, BYTE pillNum);

/*********************************************************
*NAME:          tankStopCarryingPill
*AUTHOR:        John Morrison
*CREATION DATE: 21/6/00
*LAST MODIFIED: 21/6/00
*PURPOSE:
* Someone else has picked up a pill. We should check that
* we aren't carrying it ourselves and if so drop it (The
* server said so) because this can lead to desync problems
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  pillNum - Pillbox number to drop if we are holding it
*********************************************************/
void tankStopCarryingPill(tank *value, BYTE pillNum);

/*********************************************************
*NAME:          tankLayMine
*AUTHOR:        John Morrison
*CREATION DATE: 21/1/99
*LAST MODIFIED: 21/1/99
*PURPOSE:
* Tank has been requested to lay a mine
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*  mp    - Pointer to the map strructure
*  pb    - Pointer to the pillboxes structure
*  bs    - Pointer to the bases structure
*********************************************************/
void tankLayMine(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankMineDamage
*AUTHOR:        John Morrison
*CREATION DATE: 21/1/99
*LAST MODIFIED: 20/6/00
*PURPOSE:
* A mine has exploded. Check to see if it has hurt the
* tank
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*  mp    - Pointer to the map structure
*  pb    - Pointer to the pillboxes structure
*  bs    - Pointer to the bases structure
*  mx    - Map X Co-ordinate
*  my    - Map Y Co-ordinate
*********************************************************/
void tankMineDamage(struct GameSim *sim, tank *value, BYTE mx, BYTE my, BYTE owner);

/*********************************************************
*NAME:          tankNearMines
*PURPOSE:
*  Sweep for hidden mines in the current cell and 3
*  forward cells based on tank facing direction.
*
*ARGUMENTS:
*  sim   - Game simulation
*  mx    - Map X Co-ordinate
*  my    - Map Y Co-ordinate
*  dir   - Tank facing angle in bradians (0-255). The
*          top four bits pick one of the 16 directions.
*********************************************************/
void tankNearMines(struct GameSim *sim, BYTE mx, BYTE my, BYTE dir);

/*********************************************************
*NAME:          tankCheckGroundClear
*AUTHOR:        John Morrison
*CREATION DATE: 9/2/99
*LAST MODIFIED: 9/1/00
*PURPOSE:
* Checks that the ground beneath the tank is clear (ie no
* one has built under our tank) If it is not it moves the
* tank.
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*  mp    - Pointer to the map structure
*  pb    - Pointer to the pillboxes structure
*  bs    - Pointer to the bases structure
*********************************************************/
void tankCheckGroundClear(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankAddKill
*AUTHOR:        John Morrison
*CREATION DATE: 20/3/99
*LAST MODIFIED: 20/3/99
*PURPOSE:
* We just killed a player. Add it here and update the
* frontend repectively.
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
void tankAddKill(struct GameSim *sim, tank *value);

void tankAddDeath(struct GameSim *sim, tank *value);

/*********************************************************
*NAME:          tankAddKill
*AUTHOR:        John Morrison
*CREATION DATE: 31/8/99
*LAST MODIFIED: 31/8/99
*PURPOSE:
* We just killed a player. Add it here and update the
* frontend repectively.
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  wx     - World X co-ord
*  wy     - World Y co-ord
*  tt     - Angle
*  speed  - Speed of tank
*  onBoat - are we on a boat
*********************************************************/
void tankSetLocationData(tank *value, WORLD wx, WORLD wy, TURNTYPE tt, SPEEDTYPE speed, bool onBoat);

/*********************************************************
*NAME:          tankGetNumCarriedPills
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 25/11/99
*PURPOSE:
* Returns the number of carried pills
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*********************************************************/
BYTE tankGetNumCarriedPills(tank *value);

/*********************************************************
*NAME:          tankGetGunsightLength
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 25/11/99
*PURPOSE:
* Returns the gunsight length
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*********************************************************/
BYTE tankGetGunsightLength(tank *value);
void tankSetGunsightLength(tank *value, BYTE len);

/*********************************************************
*NAME:          tankGetGunsightLength
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 25/11/99
*PURPOSE:
* Returns the tank reloading time (0 for ready to shoot)
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*********************************************************/
BYTE tankGetReloadTime(tank *value);

/*********************************************************
*NAME:          tankSetReload
*PURPOSE:
* Sets the tank reloading time
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  reload  - The reload value to set
*********************************************************/
void tankSetReload(tank *value, BYTE reload);

/*********************************************************
*NAME:          tankIsObstructed
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 25/11/99
*PURPOSE:
* Returns whether the tank is obstructed or not
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*********************************************************/
bool tankIsObstructed(tank *value);

/*********************************************************
*NAME:          tankIsNewTank
*AUTHOR:        John Morrison
*CREATION DATE: 26/11/99
*LAST MODIFIED: 26/11/99
*PURPOSE:
* Returns if this is a new tank or not (ie just died)
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*********************************************************/
bool tankIsNewTank(tank *value);

/*********************************************************
*NAME:          tankGetAutoSlowdown
*AUTHOR:        John Morrison
*CREATION DATE: 4/1/00
*LAST MODIFIED: 4/1/00
*PURPOSE:
*  Returns whether tank autoslowdown is enabled or not
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
bool tankGetAutoSlowdown(tank *value);

/*********************************************************
*NAME:          tankSetAutoSlowdown
*AUTHOR:        John Morrison
*CREATION DATE: 4/1/00
*LAST MODIFIED: 4/1/00
*PURPOSE:
*  Sets whether tank autoslowdown is enabled or not
*
*ARGUMENTS:
*  value       - Pointer to the tank structure
*  useSlowdown - TRUE if auto slowdown is used
*********************************************************/
void tankSetAutoSlowdown(tank *value, bool useSlowdown);

/*********************************************************
*NAME:          tankGetAutoHideGunsight
*AUTHOR:        John Morrison
*CREATION DATE: 4/1/00
*LAST MODIFIED: 4/1/00
*PURPOSE:
*  Returns whether tank auto show/hide gunsight is enabled
*  or not
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
bool tankGetAutoHideGunsight(tank *value);

/*********************************************************
*NAME:          tankSetAutoHideGunsight
*AUTHOR:        John Morrison
*CREATION DATE: 4/1/00
*LAST MODIFIED: 4/1/00
*PURPOSE:
*  Sets whether tank auto show/hide gunsight is enabled
*  or not
*
*ARGUMENTS:
*  value       - Pointer to the tank structure
*  useAutohide - TRUE if auto slowdown is used
*********************************************************/
void tankSetAutoHideGunsight(tank *value, bool useAutohide);

/*********************************************************
*NAME:          tankJustFired
*AUTHOR:        John Morrison
*CREATION DATE: 24/5/00
*LAST MODIFIED: 24/5/00
*PURPOSE:
*  Returns if the tank just fired or not
*
*ARGUMENTS:
*  value       - Pointer to the tank structure
*********************************************************/
bool tankJustFired(tank *value);

/*********************************************************
*NAME:          tankGetShells
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Returns the number of shells in tank
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetShells(tank *value);

/*********************************************************
*NAME:          tankGetMines
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Returns the number of mines in tank
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetMines(tank *value);

/*********************************************************
*NAME:          tankGetTrees
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Returns the number of trees in tank
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
BYTE tankGetTrees(tank *value);

/*********************************************************
*NAME:          tankSetShells
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Sets the number of shells in tank
*
*ARGUMENTS:
*  sim    - The game whose rules the caps come from
*  value  - Pointer to the tank structure
*  amount - The amount to set to
*********************************************************/
void tankSetShells(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankSetArmour
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Sets the amount of armour in tank
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  amount - The amount to set to
*********************************************************/
void tankSetArmour(tank *value, BYTE amount);

/*********************************************************
*NAME:          tankSetMines
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Sets the number of mines in tank
*
*ARGUMENTS:
*  sim    - The game whose rules the caps come from
*  value  - Pointer to the tank structure
*  amount - The amount to set to
*********************************************************/
void tankSetMines(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankSetTrees
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Sets the number of trees in tank
*
*ARGUMENTS:
*  sim    - The game whose rules the caps come from
*  value  - Pointer to the tank structure
*  amount - The amount to set to
*********************************************************/
void tankSetTrees(struct GameSim *sim, tank *value, BYTE amount);

/*********************************************************
*NAME:          tankSetModifiers
*PURPOSE:
*  Replaces the tank's whole modifier set. Each value is a
*  percentage of the classic figure, with 0 meaning classic,
*  so a zeroed struct returns the tank to stock behaviour.
*
*ARGUMENTS:
*  value - The tank structure
*  mods  - The set to store
*********************************************************/
void tankSetModifiers(tank value, const TankModifiers *mods);

/*********************************************************
*NAME:          tankGetModifiers
*PURPOSE:
*  Copies out the tank's modifier set.
*
*ARGUMENTS:
*  value - The tank structure
*  out   - Filled with the stored set
*********************************************************/
void tankGetModifiers(tank value, TankModifiers *out);

/* 0 means classic, so an unmodified tank costs one branch and no maths.
 * Takes the wide speed value as well as the byte-sized others. */
static inline int tankModPct(unsigned m) { return m == 0 ? 100 : (int)m; }

/* The fastest speed cap a speed modifier may give a tank, in world units a
 * frame. The byte-sized modifier could reach the highest speed rule (63)
 * at 255%, which is 160; the wider modifier is held to that same 160, so it
 * opens no speed the engine has not already allowed. Every wire, replay and
 * BYTE cast of a tank's speed holds it. */
#define TANK_MOD_SPEED_CAP_MAX 160

/*********************************************************
*NAME:          tankReloadTicks
*PURPOSE:
*  How long this tank waits between shots, in ticks. The
*  reload modifier scales the classic time; a percentage
*  low enough to round to zero fires every tick, which is
*  what a script asking for it meant.
*
*ARGUMENTS:
*  sim   - The game the tank belongs to
*  value - The tank structure
*********************************************************/
BYTE tankReloadTicks(struct GameSim *sim, tank value);

/*********************************************************
*NAME:          tankDamageAmount
*PURPOSE:
*  The damage one blow actually does, from its base amount
*  scaled by what the owner deals, what the victim takes and
*  what the host says the pairing is worth. owner == NEUTRAL
*  deals the classic amount. The result is rounded once and
*  capped at a byte, so no caller rounds a second time.
*
*ARGUMENTS:
*  sim    - The game both tanks belong to
*  base   - The blow's unmodified damage
*  owner  - Slot that dealt it, or NEUTRAL
*  victim - Slot taking it
*  cause  - A LAST_DEATH_BY_* value naming the blow
*  pill   - The pill index whose shell it was, or
*           DMG_NO_PILL
*********************************************************/
BYTE tankDamageAmount(struct GameSim *sim, BYTE base, BYTE owner, BYTE victim,
                      BYTE cause, BYTE pill);

/*********************************************************
*NAME:          tankBoatExitSpeed
*PURPOSE:
*  The speed at which this tank leaves a boat onto soft
*  ground: the boat speed cap scaled by the tank's speed
*  modifier. A tank capped below the cap could never reach
*  it otherwise.
*
*ARGUMENTS:
*  sim   - The game the tank belongs to
*  value - The tank structure
*********************************************************/
BYTE tankBoatExitSpeed(struct GameSim *sim, tank value);

void tankGetCarriedPillNum(tank *value, BYTE pillNum);

/*********************************************************
*NAME:          tankIsCarryingPill
*PURPOSE:
*  Returns whether this tank is carrying a named pillbox.
*
*ARGUMENTS:
*  value   - Pointer to the tank structure
*  pillNum - The pillbox number, counted from 1
*********************************************************/
bool tankIsCarryingPill(tank *value, BYTE pillNum);
void tankPutPill(struct GameSim *sim, tank *value, BYTE pillNum);


/*********************************************************
*NAME:          tankSetOnBoat
*AUTHOR:        John Morrison
*CREATION DATE: 21/8/00
*LAST MODIFIED: 21/8/00
*PURPOSE:
*  Sets the onBoat value for the tank
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  onBoat - On Boat value to set
*********************************************************/
void tankSetOnBoat(tank *value, bool onBoat);

/*********************************************************
*NAME:          tankClearBoatTrail
*PURPOSE:
*  Forgets the river square the tank was last afloat on, so
*  leaving the boat does not turn a square the tank never
*  sailed from into a boat tile.
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
void tankClearBoatTrail(tank *value);

/*********************************************************
*NAME:          tankClearResidualSpeed
*PURPOSE:
*  Throws away the sub-tick movement the tank had banked,
*  for a tank put somewhere it did not drive to.
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*********************************************************/
void tankClearResidualSpeed(tank *value);

/*********************************************************
*NAME:          tankSetSpeed
*PURPOSE:
*  Sets the speed value for the tank
*
*ARGUMENTS:
*  value - Pointer to the tank structure
*  speed - Speed value to set
*********************************************************/
void tankSetSpeed(tank *value, SPEEDTYPE speed);

BYTE tankGetFirstLeft(tank *value);
BYTE tankGetFirstRight(tank *value);
void tankSetFirstLeft(tank *value, BYTE val);
void tankSetFirstRight(tank *value, BYTE val);

/* The speed a tank moving slower than tank_min_move has saved up towards its
 * next move. No snapshot carries it, so a client that replays inputs from a
 * snapshot keeps its own record of it (client_state.h). */
BYTE tankGetResidualSpeed(tank *value);
void tankSetResidualSpeed(tank *value, BYTE val);

/* The part of a world unit on each axis, in 65536ths, that a tank under
 * tank_free_steering has travelled along its facing but not yet moved. No
 * snapshot carries it either, so a client keeps its own record of it beside
 * the residual speed. Both are 0 with the rule off. */
void tankGetTravelFrac(tank *value, int16_t *fracX, int16_t *fracY);
void tankSetTravelFrac(tank *value, int16_t fracX, int16_t fracY);

/*********************************************************
*NAME:          tankSetLastTankDeath
*AUTHOR:        Chris Lesnieski
*CREATION DATE: 04/2/09
*LAST MODIFIED: 04/2/09
*PURPOSE:
*  Sets the previous death type of the tank
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*  deathType - deathType value to set
*********************************************************/
void tankSetLastTankDeath(tank *value, int deathType);


/*********************************************************
*NAME:          tankGetLastTankDeath
*AUTHOR:        Chris Lesnieski
*CREATION DATE: 04/2/09
*LAST MODIFIED: 04/2/09
*PURPOSE:
*  Gets the previous death type of the tank
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*********************************************************/
int tankGetLastTankDeath(tank *value);


/*********************************************************
*NAME:          tankGetDeathWait
*AUTHOR:        Chris Lesnieski
*CREATION DATE: 04/2/09
*LAST MODIFIED: 04/2/09
*PURPOSE:
*  Gets the previous number of ticks left until respawn
*
*ARGUMENTS:
*  value  - Pointer to the tank structure
*********************************************************/
uint16_t tankGetDeathWait(tank *value);
void tankSetDeathWait(tank *value, uint16_t wait);

void tankResetHitCount(tank *value);
void tankAddHit(tank *value, int amount);
int tankCalcCRCSetup(tank *value);

/*********************************************************
 *NAME:          tankDeepCopy
 *PURPOSE:
 *  Creates a deep copy of a tank, including the carried
 *  pills linked list. The caller owns the returned tank
 *  and must free it with tankDestroy.
 *
 *ARGUMENTS:
 *  src - The tank to copy (may be NULL)
 *********************************************************/
tank tankDeepCopy(tank src);

/*********************************************************
 *NAME:          tankSnapToServer
 *PURPOSE:
 *  Copies all state from a server-authoritative tank into
 *  the predicted tank. Preserves client-only settings
 *  (autoSlowdown, autoHideGunsight, sightLen, showSight).
 *  Deep-copies the carried pills linked list.
 *
 *ARGUMENTS:
 *  dst - The predicted tank (destination)
 *  src - The server's authoritative tank (source)
 *********************************************************/
void tankSnapToServer(tank dst, tank src);

/*********************************************************
 *NAME:          tankSyncResources
 *PURPOSE:
 *  Copies server-authoritative resource and status fields
 *  (armour, shells, mines, trees, kills, deaths, etc.)
 *  into the predicted tank without touching position or
 *  physics state.
 *
 *ARGUMENTS:
 *  dst - The predicted tank (destination)
 *  src - The server's authoritative tank (source)
 *********************************************************/
void tankSyncResources(tank dst, tank src);

#endif
