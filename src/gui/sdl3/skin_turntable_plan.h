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
 *Name:          Skin Turntable Plan
 *Filename:      skin_turntable_plan.h
 *Purpose:
 *  The part of the Settings window's 3D preview of a skin
 *  (skin_turntable_3d.h) with no GPU and no window in it,
 *  so the unit tests can hold it to what it does:
 *
 *  - which skin a preview is of and how its view gets the
 *    skin's models: the skin the game draws is shared with
 *    the game, another skin is read for the preview alone,
 *    and the built-in look needs no skin at all;
 *  - whether a skin is 2D art alone, which shows the
 *    built-in look and a note saying so;
 *  - the small scene on the turntable: a tank, a pillbox, a
 *    tree and a base on a patch of grass;
 *  - when a view for a newly highlighted skin is started,
 *    so that moving quickly through the list makes none
 *    for the skins passed over, and one being made for a
 *    skin no longer wanted is called off;
 *  - when a picture is drawn: only while the row is shown,
 *    at no more than SKIN_TURNTABLE_FPS a second, and when
 *    the views are let go of.
 *
 *  Times are milliseconds of any clock that only goes
 *  forward.
 *********************************************************/

#ifndef SKIN_TURNTABLE_PLAN_H
#define SKIN_TURNTABLE_PLAN_H

#include <stdbool.h>
#include <stdint.h>

#include "global.h"
#include "overview_types.h"
#include "screentank.h"

#ifdef __cplusplus
extern "C" {
#endif

/* How long a skin must stay highlighted before its view is made: moving
 * through the list a row at a time faster than this makes none. */
#define SKIN_TURNTABLE_SETTLE_MS 150u
/* The most pictures drawn a second. */
#define SKIN_TURNTABLE_FPS 30u
/* Seconds the turntable takes to go once round. */
#define SKIN_TURNTABLE_TURN_SECONDS 10.0f
/* How long the turntable may go undrawn, its row hidden or the window shut,
 * before its views are let go of. */
#define SKIN_TURNTABLE_UNSEEN_MS 1000u
/* The longest path a skin is opened from (SKIN_PATH_MAX). */
#define SKIN_TURNTABLE_PATH_MAX 512

typedef enum SkinTurntableKind {
  /* The built-in models and look: the Default skin. */
  SKIN_TURNTABLE_BUILT_IN = 0,
  /* The skin the game draws, through the share the game's view holds
   * (scene3d_skin_share.h): nothing is read again for it. */
  SKIN_TURNTABLE_ACTIVE,
  /* Another skin, read for the preview alone through a brief share
   * (scene3dSkinShareHoldBrief), which leaves the game's skin as it is. */
  SKIN_TURNTABLE_OTHER
} SkinTurntableKind;

typedef struct SkinTurntableTarget {
  SkinTurntableKind kind;
  /* The active skin's serial (skinSourceSerial), for ACTIVE: a skin picked
   * again is a new one. */
  uint64_t serial;
  /* Where the skin is, for OTHER. */
  char     path[SKIN_TURNTABLE_PATH_MAX];
} SkinTurntableTarget;

/* The preview's skin for a row of the skin picker: rowId and rowPath the
 * row's id and folder or archive ("" or NULL for the Default row), activeId
 * the id of the skin the game draws ("" for the built-in) and activeSerial
 * its source's serial. standIn is set while WINBOLO_DEBUG_SKIN3D stands in
 * for every skin (scene3dSkinHostStandIn), which every preview then shows,
 * as every other host does. */
void skinTurntableTargetFor(SkinTurntableTarget *out, const char *rowId,
                            const char *rowPath, const char *activeId,
                            uint64_t activeSerial, bool standIn);

bool skinTurntableTargetSame(const SkinTurntableTarget *a,
                             const SkinTurntableTarget *b);

/* Whether a skin is 2D art alone, which leaves the 3D view as it is built:
 * nothing in its 3d/ folder (holds3d) and no keys in its [Scene3d],
 * [Scene3dPalette], [Scene3dBuildings] or [Scene3dCover] sections (keys,
 * their count together). */
bool skinTurntableIs2dOnly(bool holds3d, int keys);

/* Whether the line under the picture says the skin does not change the 3D
 * view: for a skin of 2D art alone, but not for the Default skin, which is
 * the built-in look itself. */
bool skinTurntableNote(SkinTurntableKind kind, bool only2d);

/* The scene on the turntable, the same for every skin: a patch of grass
 * SKIN_TURNTABLE_PATCH squares a side round the map's middle with a pillbox,
 * a forest square and a base on it, every square live and in sight and the
 * rest of the map not seen, and the player's own tank in the middle. om is
 * filled whole; tanks holds the one tank. (*cx, *cy) is the middle of the
 * patch, which the camera turns about. */
#define SKIN_TURNTABLE_PATCH 17
#define SKIN_TURNTABLE_LEFT  120
#define SKIN_TURNTABLE_TOP   120
/* Where each thing stands, by square. */
#define SKIN_TURNTABLE_TANK_X 128
#define SKIN_TURNTABLE_TANK_Y 128
#define SKIN_TURNTABLE_PILL_X 127
#define SKIN_TURNTABLE_PILL_Y 127
#define SKIN_TURNTABLE_TREE_X 129
#define SKIN_TURNTABLE_TREE_Y 127
#define SKIN_TURNTABLE_BASE_X 128
#define SKIN_TURNTABLE_BASE_Y 129
void skinTurntableScene(OverviewMap *om, screenTanks *tanks, float *cx,
                        float *cy);

/* Which way the camera faces, in radians clockwise from north, after
 * turnSeconds of turning. */
float skinTurntableHeading(float turnSeconds);

/* Whether a picture is due, the last drawn at lastMs (0 for none). */
bool skinTurntableDue(uint32_t lastMs, uint32_t nowMs);

/* Whether a turntable last drawn at lastDrawnMs (0 for never) has gone
 * unseen long enough for its views to be let go of. */
bool skinTurntableUnseen(uint32_t lastDrawnMs, uint32_t nowMs);

/* The most a side of the turntable's shadow map need be for a picture side
 * pixels square (scene3dViewSetShadowSideMost): the least power of two that
 * is at least SKIN_TURNTABLE_SHADOW_TEXELS times the side and at least
 * SKIN_TURNTABLE_SHADOW_LEAST, which draws its shadows as the full map does
 * at that size; 0, no limit, for a side so big that it comes to more than
 * the largest map. Under SKIN_TURNTABLE_SHADOW_LEAST the shadows of the
 * trees and the pillbox change shape, whatever the picture's size; at it
 * they are drawn as the full map draws them up to 936 pixels a side. */
#define SKIN_TURNTABLE_SHADOW_TEXELS  1
#define SKIN_TURNTABLE_SHADOW_LEAST   1024
#define SKIN_TURNTABLE_SHADOW_LARGEST 4096
int skinTurntableShadowSide(int side);

/* What to do about the views, from frame to frame. */
typedef enum SkinTurntableStep {
  SKIN_TURNTABLE_WAIT = 0, /* nothing now */
  SKIN_TURNTABLE_START,    /* make a view for plan->making */
  SKIN_TURNTABLE_CALL_OFF  /* the view being made is no longer wanted */
} SkinTurntableStep;

typedef struct SkinTurntablePlan {
  SkinTurntableTarget wanted;   /* the skin highlighted now */
  bool                haveWanted;
  uint32_t            wantedSince;
  SkinTurntableTarget making;   /* the skin a view is being made for */
  bool                busy;
  bool                calledOff;
  SkinTurntableTarget shown;    /* the skin of the view there is */
  bool                haveShown;
  int                 started;  /* views started, for the tests */
} SkinTurntablePlan;

void skinTurntablePlanReset(SkinTurntablePlan *plan);

/* The skin highlighted at nowMs. */
void skinTurntablePlanWant(SkinTurntablePlan *plan,
                           const SkinTurntableTarget *target, uint32_t nowMs);

/* What to do at nowMs: start a view once the skin wanted has stayed so for
 * SKIN_TURNTABLE_SETTLE_MS and is neither shown nor being made (none is
 * started while another is being made), or call off one being made for a
 * skin no longer wanted (once). START marks the plan busy. */
SkinTurntableStep skinTurntablePlanStep(SkinTurntablePlan *plan,
                                        uint32_t nowMs);

/* The view being made is done: true where it is still the one wanted, which
 * the caller then shows; false where it is to be thrown away. */
bool skinTurntablePlanDone(SkinTurntablePlan *plan);

/* Whether the skin wanted is not yet the one shown: for a spinner. */
bool skinTurntablePlanLoading(const SkinTurntablePlan *plan);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_TURNTABLE_PLAN_H */
