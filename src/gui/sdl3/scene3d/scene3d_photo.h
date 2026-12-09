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
 *Name:          Scene3D photo mode
 *Filename:      scene3d_photo.h
 *Purpose:
 *  The numbers behind the game's photo mode, with nothing
 *  drawn and no SDL calls: where it may be had, the camera
 *  the player flies while the game stands still and how far
 *  it may go, the names the pictures are saved under, which
 *  of the window's events it keeps from the game, and the
 *  camera put back as it was when the mode is left.
 *
 *  Photo mode hides the game's interface and lets the
 *  player save the 3D picture. In a game the player alone
 *  is in, the game is paused by the player's own pause (the
 *  pause key's) and the camera comes off the tank to be
 *  flown round the still world. In a game other players
 *  share nothing can be paused for them and a free camera
 *  could look round for the player, so there the camera and
 *  the game go on as they were and only the interface goes
 *  (SCENE3D_PHOTO_IN_NETWORK_GAME).
 *
 *  The flown camera reaches only places the game's own 3D
 *  camera reaches: the same slide from the low chase angle
 *  to straight down, with the look round's lower limit
 *  below that; no further off than the furthest zoom rung
 *  and no nearer than the nearest the slide allows; the
 *  point it looks at on the map, within
 *  SCENE3D_PHOTO_TRAVEL squares of where it looked when the
 *  mode began, and held to the classic view's window where
 *  the server's overview window follows the view; and a lens
 *  that may narrow the picture but never widen it. The view
 *  draws the same sight and fog for it as for any camera.
 *********************************************************/

#ifndef SCENE3D_PHOTO_H
#define SCENE3D_PHOTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scene3d_camera.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- where it may be had ---- */

typedef enum {
  SCENE3D_PHOTO_NONE = 0, /* not offered now */
  SCENE3D_PHOTO_STILL,    /* the interface hidden and pictures saved; the
                             camera and the game go on as they were */
  SCENE3D_PHOTO_FULL      /* that, with the game paused and the camera free */
} Scene3dPhotoKind;

/* What photo mode is in a game other players share, handed out as it is
 * by scene3dPhotoKindFor. It must not be SCENE3D_PHOTO_FULL, as the game
 * cannot be paused for them, and nothing changes it if it is; nor
 * SCENE3D_PHOTO_NONE, which would come with no reason given. */
#define SCENE3D_PHOTO_IN_NETWORK_GAME SCENE3D_PHOTO_STILL

/* Why it is not offered, for the one line that says so. */
typedef enum {
  SCENE3D_PHOTO_WHY_NONE = 0,  /* it is offered */
  SCENE3D_PHOTO_WHY_NO_GAME,   /* no game is under way */
  SCENE3D_PHOTO_WHY_NO_3D,     /* the 3D view does not have the picture */
  SCENE3D_PHOTO_WHY_NO_TANK,   /* the player has no tank on the map */
  SCENE3D_PHOTO_WHY_NETWORK    /* a network game, with none offered there:
                                  not given while
                                  SCENE3D_PHOTO_IN_NETWORK_GAME offers the
                                  still kind */
} Scene3dPhotoWhy;

typedef struct Scene3dPhotoPlace {
  bool gameRunning;      /* a game is under way */
  bool view3dShown;      /* the 3D view has the picture, not on its way to
                            the 2D map */
  bool haveTank;         /* the player has a tank on the map */
  bool network;          /* other players share the game */
  bool soloPauseAllowed; /* the player's own pause may be used now */
} Scene3dPhotoPlace;

/* The kind of photo mode the place allows, and in *why (which may be NULL)
 * the reason when that is none. A game the player alone is in whose pause
 * may not be used now (its start delay, say) has the still kind. */
Scene3dPhotoKind scene3dPhotoKindFor(const Scene3dPhotoPlace *place,
                                     Scene3dPhotoWhy *why);

/* ---- the flown camera ---- */

/* How far the point the camera looks at may go from where it looked when the
 * mode began, in squares. */
#define SCENE3D_PHOTO_TRAVEL       16.0f
/* How much the lens may narrow the picture: the field of view times this at
 * the narrowest. It never widens it. */
#define SCENE3D_PHOTO_LENS_MIN     0.35f
/* Squares a second a move key or a full stick moves the point looked at, at
 * the rig's own distance; it goes faster further off and with fast held. */
#define SCENE3D_PHOTO_MOVE_RATE    6.0f
#define SCENE3D_PHOTO_FAST         3.0f
#define SCENE3D_PHOTO_TURN_RATE    1.6f  /* radians a second, a turn key */
#define SCENE3D_PHOTO_TILT_RATE    0.7f  /* tilt a second, a tilt key */
#define SCENE3D_PHOTO_ZOOM_RATE    1.2f  /* the distance's log a second */
#define SCENE3D_PHOTO_LENS_RATE    0.9f  /* the lens's log a second */
#define SCENE3D_PHOTO_WHEEL_STEP   0.15f /* the distance's log a wheel notch */
#define SCENE3D_PHOTO_TURN_PER_PX  0.006f /* radians a pixel of a turning drag */
#define SCENE3D_PHOTO_TILT_PER_PX  0.004f /* tilt a pixel of the same drag */
/* How fast what is shown follows what the hands asked for, per second. */
#define SCENE3D_PHOTO_EASE         10.0f

typedef struct Scene3dPhotoCam {
  float x, y;    /* the point looked at, in map squares */
  float heading; /* the way the camera faces, radians clockwise from north */
  float tilt;    /* -1 the lowest look, 0 the chase angle, 1 straight down */
  float zoom;    /* the eye's distance as a multiple of the rig's
                    (scene3dViewSetZoom) */
  float lens;    /* the field of view's share, SCENE3D_PHOTO_LENS_MIN..1 */
} Scene3dPhotoCam;

typedef struct Scene3dPhotoLimits {
  float homeX, homeY; /* where the camera looked when the mode began */
  float travel;       /* the most squares from there; 0 none */
  float mapSize;      /* squares across the map */
  /* The classic view's window the camera is held to where the server's
   * overview window follows the view (scene3dFreeCamHoldToWindow): its
   * squares across, 0 for none, and the tank it must hold. */
  float windowSquares;
  float tankX, tankY;
} Scene3dPhotoLimits;

/* This frame's hands on the camera. A zero leaves that part alone. */
typedef struct Scene3dPhotoInput {
  float dt;            /* seconds since the last frame */
  float across, ahead; /* moving, -1..1: + right, + away along the ground */
  float turn;          /* turning, -1..1: + to the right */
  float tilt;          /* tilting, -1..1: + towards straight down */
  float zoom;          /* -1..1: + further off */
  float lens;          /* -1..1: + wider, back to the normal picture */
  float dragX, dragY;  /* a turning drag's pixels: across turns, up tilts
                          towards straight down */
  float panX, panY;    /* a moving drag's pixels, the ground following the
                          pointer, at pxPerSquare pixels a square */
  float pxPerSquare;
  int   wheel;         /* wheel notches, + nearer */
  bool  fast;          /* move faster */
  bool  home;          /* back to where the camera was when the mode began */
} Scene3dPhotoInput;

typedef struct Scene3dPhotoState {
  Scene3dPhotoCam start; /* as the mode began */
  Scene3dPhotoCam want;  /* where the hands have asked for */
  Scene3dPhotoCam shown; /* where it is drawn, easing towards want */
} Scene3dPhotoState;

/* Starts at cam, as it is drawn now. */
void scene3dPhotoBegin(Scene3dPhotoState *s, const Scene3dPhotoCam *cam);

/* The furthest and the nearest the eye may be, as a view's zoom: the zoom
 * rungs' two ends, the nearest as the slide allows (scene3dCameraZoomNearest). */
float scene3dPhotoZoomFurthest(void);
float scene3dPhotoZoomNearest(float slide);

/* The slide (0..1) and the look's pitch (radians, 0 or below: lower than the
 * chase angle) a tilt is drawn at. */
void scene3dPhotoTiltPose(float tilt, float *slide, float *lookPitch);

/* The camera held to every limit: the tilt to -1..1, the zoom to the rungs'
 * ends at its slide, the lens to SCENE3D_PHOTO_LENS_MIN..1, the heading to
 * 0..two pi, and the point looked at within the travel, then on the map,
 * then in the classic window. */
void scene3dPhotoHold(Scene3dPhotoCam *cam, const Scene3dPhotoLimits *lim);

/* One frame: the hands move what is wanted, which is held to the limits,
 * and what is shown eases towards it. Home goes back to the start. */
void scene3dPhotoStep(Scene3dPhotoState *s, const Scene3dPhotoLimits *lim,
                      const Scene3dPhotoInput *in);

/* ---- the pause ---- */

/* Whether photo mode coming up turns the player's own pause on: for the
 * full kind alone, and not when the player has it on already. */
bool scene3dPhotoPausesOnEnter(Scene3dPhotoKind kind, bool pausedAlready);
/* Whether photo mode going turns it off again: only a pause photo mode
 * turned on itself, and only while it is still on. */
bool scene3dPhotoUnpausesOnLeave(bool pausedIt, bool pausedNow);

/* ---- leaving ---- */

/* Puts back a camera as it was when the mode began (copied from the view
 * before the camera was flown), all but what ties it to its view: its size,
 * its entity state and its record of the ground stay the camera's own. */
void scene3dPhotoCameraPutBack(Scene3dCamera *cam, const Scene3dCamera *saved);

/* ---- pictures ---- */

/* The file a picture is saved to: dir/winbolo-YYYYMMDD-HHMMSS.png for the
 * moment given, or with -2, -3 and so on before the .png, the first that
 * taken() says is not there. dir is written as given with a '/' after it
 * (none when it already ends in one). false when no name is free in 999
 * tries or out (cap bytes) is too small. The file name alone starts at
 * out + *nameAt, where nameAt is not NULL. */
bool scene3dPhotoFileName(char *out, size_t cap, const char *dir, int year,
                          int month, int day, int hour, int minute,
                          int second,
                          bool (*taken)(const char *path, void *ctx),
                          void *ctx, size_t *nameAt);

/* ---- the window's events ---- */

/* What photo mode does with an event of the game's window, by its SDL event
 * type: */
typedef enum {
  SCENE3D_PHOTO_EVENT_PASS = 0, /* goes on to ImGui and the game as ever */
  SCENE3D_PHOTO_EVENT_TAKE,     /* photo mode's alone (a key, the pointer,
                                   the wheel, a button, a touch, a pad):
                                   neither ImGui nor the game sees it */
  SCENE3D_PHOTO_EVENT_RELEASE   /* a key or button let go: ImGui is told, so
                                   nothing it saw pressed stays held, and the
                                   game is not */
} Scene3dPhotoEvent;
Scene3dPhotoEvent scene3dPhotoEventRoute(uint32_t type);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_PHOTO_H */
