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
 *Name:          Scene3D Camera
 *Filename:      scene3d_camera.h
 *Purpose:
 *  The 3D view's matrix arithmetic and its one camera rig.
 *
 *  Matrices are float[16], column-major, for column
 *  vectors, with clip depth 0 at the near plane and 1 at
 *  the far plane, as scene3d_types.h lays down.
 *
 *  The rig has one control, `slide`:
 *    0  a low chase camera behind the tank, turning with
 *       the tank's heading, looking over it at the ground
 *       ahead;
 *    1  straight down on the tank with north up, far
 *       enough away to show most of the 29x29 squares the
 *       server feeds a client.
 *  Between the two the camera stays close for the first
 *  half of the slide (about 14 squares from what it looks
 *  at when slide is 0.5) and pulls out to the whole block
 *  over the last third: distance, pitch and field of view
 *  each follow slide raised to a power, SCENE3D_CAM_*_EASE.
 *  How far ahead of the tank it looks moves in a straight
 *  line with slide. Below SCENE3D_CAM_FOLLOW_UNTIL the
 *  camera turns with the tank; from there up it looks
 *  north, and never part way between, so the map never
 *  swings as the tank turns.
 *
 *  Things the player may choose change that. The top of the
 *  slide may stop short of straight down
 *  (scene3dCameraSetTopPitch), for a tilted picture of the
 *  whole block. The turn behind the tank may be smoothed
 *  (scene3dCameraSetTurnTime), so it starts and stops gently
 *  and lags a tank that spins. And straight down kept
 *  (scene3dCameraSetTopDown) keeps north up and looks
 *  straight down at every slide, so the slide only brings
 *  the camera nearer or takes it further off.
 *
 *  What is watched may be a thing that stands still and
 *  faces no way, a pillbox or a base in an item view. Set
 *  Scene3dCamera.item for it: the camera then looks north,
 *  straight at it with it in the middle of the picture,
 *  from higher and further off at the low end of the slide.
 *********************************************************/

#ifndef SCENE3D_CAMERA_H
#define SCENE3D_CAMERA_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The rig at slide 0 and at slide 1. Angles in degrees, lengths in squares. */
#define SCENE3D_CAM_CHASE_PITCH      24.0f /* below the horizon */
#define SCENE3D_CAM_TOP_PITCH        90.0f
#define SCENE3D_CAM_CHASE_DISTANCE   7.0f  /* eye to the point looked at */
#define SCENE3D_CAM_CHASE_FOV        58.0f /* vertical */
#define SCENE3D_CAM_TOP_FOV          30.0f
#define SCENE3D_CAM_CHASE_LOOK_AHEAD 3.0f  /* looked-at point, ahead of tank */
#define SCENE3D_CAM_TOP_SPAN         26.0f /* squares across the shorter side
                                              of the view at slide 1 */
/* The powers slide is raised to for each of these; 1 is a straight line. */
#define SCENE3D_CAM_DISTANCE_EASE    2.6f
#define SCENE3D_CAM_PITCH_EASE       1.3f
#define SCENE3D_CAM_FOV_EASE         1.5f
/* Below this slide the camera turns with the tank's heading, all of it; at
 * or above, it looks north. Passing it either way, the camera turns to the
 * new direction in its own time (SCENE3D_CAM_YAW_RATE). */
#define SCENE3D_CAM_FOLLOW_UNTIL      0.60f
/* The low end of the slide round a thing that stands still (Scene3dCamera's
 * item): higher and further off than behind a tank, and looking straight at
 * it. */
#define SCENE3D_CAM_ITEM_PITCH        42.0f
#define SCENE3D_CAM_ITEM_DISTANCE     9.5f
#define SCENE3D_CAM_NEAR_CHASE        0.1f
#define SCENE3D_CAM_NEAR_TOP          4.0f
#define SCENE3D_CAM_FAR               420.0f
/* How quickly the camera closes on where it should be, per second: the gap
 * shrinks by 1 - exp(-rate * dt) each update. */
#define SCENE3D_CAM_YAW_RATE          5.0f
/* When the turn behind the tank is not smoothed, a change in the way the
 * camera should face of no more than this in one update, radians, is the
 * tank turning, and the camera turns by all of it at once: the picture turns
 * with the tank and stops when it stops. Anything larger is a change of
 * view, which the camera still comes round to at SCENE3D_CAM_YAW_RATE. */
#define SCENE3D_CAM_YAW_CARRY_MAX     0.2f
#define SCENE3D_CAM_MOVE_RATE         14.0f
/* A tank that moves further than this in one update has respawned or been
 * swapped for another, and the camera cuts to it. */
#define SCENE3D_CAM_CUT_DISTANCE      6.0f
/* A look round (scene3dCameraLookHold): the lowest the camera may be brought,
 * in degrees below the horizon, and how quickly it goes back to its own place
 * once let go, per second as the rates above. */
#define SCENE3D_CAM_LOOK_MIN_PITCH    8.0f
#define SCENE3D_CAM_LOOK_RETURN_RATE  9.0f
/* The lowest the top of the slide may be brought from straight down
 * (scene3dCameraSetTopPitch), in degrees below the horizon, and the longest
 * the turn behind the tank may be smoothed over (scene3dCameraSetTurnTime),
 * in seconds. A time under SCENE3D_CAM_TURN_TIME_MIN is no smoothing. */
#define SCENE3D_CAM_TOP_PITCH_MIN     45.0f
#define SCENE3D_CAM_TURN_TIME_MAX     2.0f
#define SCENE3D_CAM_TURN_TIME_MIN     0.02f

/* How the chase camera picks the way it faces from the tank's aim
 * (scene3dCameraSetHeadingMode). New ways go on the end, before
 * SCENE3D_CAM_HEADING_COUNT: the number is what the prefs keep. */
typedef enum {
  /* Straight behind the aim at all times. */
  SCENE3D_CAM_HEADING_FOLLOW = 0,
  /* A bubble round the tank: a circle on the ground the tank drives about
   * in while the camera stays still. A soft push on its edge drags the
   * bubble along, with the camera fixed to it; a hard punch through pops it,
   * and the camera swings quickly round to behind the tank
   * (scene3dCameraBubbleStep). */
  SCENE3D_CAM_HEADING_BUBBLE = 1,
  /* The player's own: the camera stays on the tank, and faces where the
   * player turns it with a look round (yaw and pitch), never turning with
   * the aim. Home or the follow key brings it back to behind the aim
   * (scene3dCameraManualToAim). */
  SCENE3D_CAM_HEADING_MANUAL = 2,
  SCENE3D_CAM_HEADING_COUNT
} Scene3dCamHeadingMode;
/* Bubble. Lengths are squares (tiles), speeds squares a second. For scale:
 * a tank's top speed is 16 world units a game tick on road (3.1 squares a
 * second), 12 on grass (2.3), 6 in forest (1.2); full speed from a stop
 * takes about 1.3 s on road.
 * - RADIUS: the bubble round the tank.
 * - POP_SPEED: a push out through the edge this fast or faster pops it.
 *   The push is the tank's speed along the edge's outward direction,
 *   smoothed over VEL_TAU seconds. Full speed on road or grass pops; a
 *   gentle push, or full speed in forest, only slides the bubble.
 * - POP_MIN_TURN_DEG: a pop happens only when it would turn the camera at
 *   least this far (the aim this far from the camera's facing). Driving
 *   straight ahead the camera is already behind the tank: it slides.
 * - POP_EASE_MS: the swing round to behind the tank after a pop, eased out,
 *   facing and place together.
 * - JUMP: a tank this far outside the bubble in one update has respawned
 *   or been moved: the bubble starts again on it, with no swing.
 * - BACK_COS: a push is "backwards" (toward the camera) when the edge it
 *   is on faces within 60 degrees of straight at the camera (cos 60).
 * - ZOOM_OUT: a soft backwards push takes the camera this share further
 *   out (distance and height), eased in ZOOM_OUT_TAU seconds. It stays out
 *   until the tank moves forward (away from the camera) at RECOVER_SPEED
 *   or faster, or the bubble pops; then it eases back in ZOOM_IN_TAU
 *   seconds (about 1 s to settle). ZOOM_PUSH_MIN is the least backwards
 *   push that counts. */
#define SCENE3D_CAM_BUBBLE_RADIUS            2.5f
#define SCENE3D_CAM_BUBBLE_POP_SPEED         1.8f
#define SCENE3D_CAM_BUBBLE_VEL_TAU           0.12f
#define SCENE3D_CAM_BUBBLE_POP_MIN_TURN_DEG  30.0f
#define SCENE3D_CAM_BUBBLE_POP_EASE_MS       350.0f
#define SCENE3D_CAM_BUBBLE_JUMP              4.0f
#define SCENE3D_CAM_BUBBLE_BACK_COS          0.5f
#define SCENE3D_CAM_BUBBLE_ZOOM_OUT          0.35f
#define SCENE3D_CAM_BUBBLE_ZOOM_OUT_TAU      0.25f
#define SCENE3D_CAM_BUBBLE_ZOOM_IN_TAU       0.33f
#define SCENE3D_CAM_BUBBLE_ZOOM_PUSH_MIN     0.2f
#define SCENE3D_CAM_BUBBLE_RECOVER_SPEED     0.3f

/* The bubble's state (scene3dCameraBubbleStep). All on the ground: x east,
 * z south, in squares; yaw radians clockwise from north. */
typedef struct Scene3dCamBubble {
  bool  valid;     /* false: the next step starts it on the tank */
  float cx, cz;    /* the bubble's centre */
  float yaw;       /* the way the camera faces, once any swing is done */
  /* A pop's swing: from where the centre and facing were, by turn radians
   * (signed, may be a half turn either way), easeT 0..1 through it. */
  float fromX, fromZ, fromYaw, turn, easeT;
  float lastX, lastZ; /* the tank at the last step */
  float vx, vz;    /* the tank's velocity, smoothed */
  float zoom;      /* 1 normal; up to 1 + SCENE3D_CAM_BUBBLE_ZOOM_OUT */
  bool  zoomHeld;  /* out after a backwards push, until it moves forward */
  bool  popped;    /* the last step popped it */
  bool  pushing;   /* the last step had the tank on the edge, pushing */
} Scene3dCamBubble;

/* ---- matrices ---- */

void scene3dMatIdentity(float out[16]);

/* out = a * b. out may be a or b. */
void scene3dMatMul(float out[16], const float a[16], const float b[16]);

/* Right-handed, looking down -Z, y up, depth 0..1. fovY in radians. */
void scene3dMatPerspective(float out[16], float fovY, float aspect,
                           float nearZ, float farZ);

/* Right-handed view matrix. up need not be exactly square to the view
 * direction but must not be along it. */
void scene3dMatLookAt(float out[16], const float eye[3], const float target[3],
                      const float up[3]);

/* False, with out untouched, for a matrix that has no inverse. out may be
 * m. */
bool scene3dMatInvert(float out[16], const float m[16]);

/* Places a model: turned to a heading (radians clockwise from north seen
 * from above), scaled evenly, then moved to (x, y, z). */
void scene3dMatModel(float out[16], float x, float y, float z, float heading,
                     float scale);

/* out = m * (x, y, z, w). */
void scene3dMatTransform(float out[4], const float m[16], float x, float y,
                         float z, float w);

/* ---- the camera rig ---- */

typedef struct Scene3dCamera {
  /* Set by the caller through the functions below. */
  float slide;      /* 0 chase .. 1 top-down */
  float viewW;      /* the view's size in pixels */
  float viewH;
  /* Smoothed state. */
  float focus[3];   /* where the tank is taken to be */
  float followYaw;  /* the way the rig itself would look along the ground:
                       behind the tank or north, radians clockwise from north,
                       in -pi..pi */
  float wantYawLast; /* the way the rig was last asked to face, to tell
                        the tank turning from a change of view */
  float followYawRate; /* how fast followYaw is turning, radians a second:
                          kept only while the turn is smoothed (turnTime) */
  float lookYaw;    /* a look round, added to followYaw and to the rig's
                       pitch: 0 unless the player is looking round, the */
  float lookPitch;  /* camera is on its way back, or a look was left
                       standing (lookKeep, lookStay) */
  bool  lookHeld;   /* the player is looking round now */
  bool  lookTurned; /* and has turned the look since taking hold of it: a
                       press with no drag leaves the camera alone */
  bool  lookKeep;   /* a look let go stays where it was left
                       (scene3dCameraLookKeep) */
  bool  lookStay;   /* and the same whatever lookKeep says: the player's
                       own choice (scene3dCameraLookStay) */
  float yaw;        /* the way the camera looks along the ground, radians
                       clockwise from north, in -pi..pi: followYaw and
                       lookYaw together */
  bool  placed;     /* false until the first update */
  /* Worked out by every update and by scene3dCameraRefresh. */
  float pitch;      /* radians below the horizon */
  float distance;   /* eye to target */
  float fovY;       /* radians */
  float nearZ, farZ;
  float eye[3];
  float target[3];
  float view[16];
  float proj[16];
  float viewProj[16];
  float invViewProj[16];
  /* A shake, which every update takes from the entity builder's explosions
   * (scene3dEntitiesTakeShake) and runs down: both the eye and what it looks
   * at are moved a little, more the further the eye stands off. */
  float shake;      /* 0 still .. 1 the hardest */
  float shakeClock; /* seconds, for the wobble */
  bool  shakeOff;   /* set to keep this camera still */
  /* Set by the caller, before an update, to run the shake by the world's
   * time (scene3d_world_clock.h) and not the update's: shakeStep seconds,
   * 0 holding it as it is while the world stands still. False, which
   * scene3dCameraInit leaves, runs it by the update's dt. */
  bool  shakeStepGiven;
  float shakeStep;
  /* The entity state the shake and the player's own wreck are asked of: the
   * one the view that owns this camera builds its placements with. NULL,
   * which scene3dCameraInit leaves, is the one the process keeps. */
  struct Scene3dEntityState *entities;
  /* Set by the caller, before an update, while what the camera is given to
   * follow is not a tank: it stands still and its heading means nothing.
   * False, which scene3dCameraInit leaves, is a tank. */
  bool  item;
  float itemBlend;  /* 0 a tank's framing .. 1 an item's; eased by updates */
  /* Set by the caller, before an update, once what the camera follows is
   * the player's own fireball after their tank blew up, and cleared when it
   * follows a tank again: the wreck does not hold it (see
   * scene3dCameraUpdate). False, which scene3dCameraInit leaves, lets the
   * wreck hold it. */
  bool  fireFollowed;
  float fireBlend;  /* 1 on the fireball .. 0 on a tank, eased by updates:
                       the camera looks at the fireball itself, not ahead
                       of it as it does of a tank */
  /* Set through scene3dCameraSetOffTank while the player has moved the
   * camera off the tank. False, which scene3dCameraInit leaves, follows. */
  bool  offTank;
  /* Set by the caller, before an update, while the player's rig moves the
   * camera off the rig's own place: a pan across or ahead, or a raise
   * (Scene3dCamRig). With it, or with a look round left standing
   * (lookYaw, lookPitch), the camera is on the tank itself and turns with
   * its aim exactly, whatever headingMode says: Bubble is a way to place
   * the rig's own camera, and the player's rig lives in
   * the tank's frame. False, which scene3dCameraInit leaves, is no rig. */
  bool  rigSet;
  float offBlend;   /* 1 off the tank .. 0 following: 1 at once when the
                       camera leaves the tank, eased back to 0 by updates
                       once it follows again */
  /* The player's choices, set through scene3dCameraSetTopDown,
   * scene3dCameraSetTopPitch and scene3dCameraSetTurnTime. All are 0, which
   * scene3dCameraInit leaves: a camera that turns with the tank at once and
   * goes to straight down. */
  bool  topDown;    /* straight down at every slide (scene3dCameraSetTopDown) */
  float topDownBlend; /* 0 the rig's own pitch .. 1 straight down; eased by
                         updates */
  float topPitch;   /* degrees below the horizon at slide 1; 0 is
                       SCENE3D_CAM_TOP_PITCH */
  float turnTime;   /* seconds the turn behind the tank is smoothed over */
  int   headingMode; /* a Scene3dCamHeadingMode; 0 (follow the aim) unless
                        set (scene3dCameraSetHeadingMode) */
  /* Bubble (SCENE3D_CAM_HEADING_BUBBLE); bubble.valid is false until the
   * first update in the bubble, and after anything that leaves it (straight down,
   * an item, off the tank, the player's rig). */
  Scene3dCamBubble bubble;
  /* Manual (SCENE3D_CAM_HEADING_MANUAL): the rig's own facing, which a look
   * round goes on top of. manualValid is false until the first update in
   * Manual after the mode is chosen; it lasts through a respawn, straight
   * down, an item view and a camera off the tank, and a new game starts it
   * again behind the aim (scene3dCameraManualForget). manualToAim is set while
   * the facing eases back to behind the aim (scene3dCameraManualToAim), and
   * manualAim is the aim at the last update. manualBack is set once the
   * facing has been sent back to behind the aim, so the tank's own turns
   * after that do not count as the facing being off it
   * (scene3dCameraManualOffAim); the player turning the camera again
   * (scene3dCameraLookBy) clears it. manualAside is set while something else
   * has the camera's facing (straight down, an item view, a camera off the
   * tank, the player's own fireball, a slide past following): the facing
   * then eases back to the player's at the rate a look let go eases back,
   * not in one frame. */
  bool  manualValid;
  bool  manualToAim;
  bool  manualBack;
  bool  manualAside;
  float manualYaw;
  float manualAim;
  /* The field of view's share, for a lens narrowing the picture: 0, which
   * scene3dCameraInit leaves, or 1 is the rig's own. */
  float lens;
  /* The field of view held at every slide, radians. 0, which
   * scene3dCameraInit leaves, is the rig's own, which narrows as the slide
   * goes towards straight down. */
  float heldFov;
  /* The record of the ground a pick is made against: the one the view that
   * owns this camera syncs (scene3d_ground.h). NULL, which scene3dCameraInit
   * leaves, is the map of whichever record was synced last in the process. */
  const struct Scene3dGroundSeen *ground;
} Scene3dCamera;

/* A camera at slide 0 with a 16:9 view, waiting for its first update. */
void scene3dCameraInit(Scene3dCamera *cam);

/* The view's size in pixels. Takes effect at the next update or refresh. */
void scene3dCameraSetViewport(Scene3dCamera *cam, float width, float height);

/* Held to 0..1. Takes effect at the next update or refresh. */
void scene3dCameraSetSlide(Scene3dCamera *cam, float slide);

/* A look round. While held, scene3dCameraLookBy turns the camera about what
 * it follows: yaw radians to the right and pitch radians further above it,
 * each added to what the look has already turned. The camera keeps following
 * the tank's place. From the first LookBy until it is let go only LookBy turns
 * it: the tank turning under it does not, and the look is left as the turn
 * from the way the rig then faces. (Off the tank the heading given is the
 * camera's own facing, and still turns it.) It can be brought no lower than SCENE3D_CAM_LOOK_MIN_PITCH and
 * no higher than straight down. Let go, the camera goes back the short way to
 * where the rig puts it, over the next updates. LookBy does nothing unless
 * held. Both take effect at the next update or refresh. */
void scene3dCameraLookHold(Scene3dCamera *cam, bool held);
void scene3dCameraLookBy(Scene3dCamera *cam, float yaw, float pitch);

/* While keep is set, a look that is let go stays where the player left it
 * instead of going back: for a camera the player has moved off the tank and
 * is pointing where they like. Cleared, a look left standing goes back the
 * short way over the next updates, as one let go does. Off unless set. */
void scene3dCameraLookKeep(Scene3dCamera *cam, bool keep);

/* While stay is set, a look let go stays where the player left it on or
 * off the tank, as a turn from the way the rig faces (behind the tank, or
 * north), whatever scene3dCameraLookKeep says: the player's camera rig.
 * Straight down hides such a look but keeps it. Cleared, the look goes back
 * to none unless kept. Off unless set. */
void scene3dCameraLookStay(Scene3dCamera *cam, bool stay);

/* A camera the player has moved off the tank. While off is set, what an
 * update is given is the point the camera looks at and the way it faces:
 * there is no look-ahead at any slide, so a change of slide or zoom turns the
 * camera about that point and leaves it in the middle of the picture, and the
 * facing is the heading given at every slide, never north from
 * SCENE3D_CAM_FOLLOW_UNTIL up. A look round goes on top of it.
 * Setting it moves the camera's focus to the point it looks at now
 * (scene3dCameraLookedAt), so the picture does not move at the switch; the
 * caller then hands updates that point and cam->followYaw to keep it where it
 * is. Cleared, the look-ahead comes back over the next updates at
 * SCENE3D_CAM_YAW_RATE, and the facing goes back to the rig's. Takes effect
 * at the next update or refresh. */
void scene3dCameraSetOffTank(Scene3dCamera *cam, bool off);

/* The field of view the rig has at a slide, top to bottom in radians. */
float scene3dCameraRigFov(float slide);

/* Holds the field of view at fov radians whatever the slide, so a tilt does
 * not zoom through the lens. 0 is the rig's own again. Takes effect at the
 * next update or refresh. */
void scene3dCameraHoldFov(Scene3dCamera *cam, float fov);

/* Straight down at every slide. While set, the camera looks straight down
 * with north at the top however near or far the slide and the zoom put it:
 * it does not turn with the tank at any slide, and stands as it does round a
 * thing with no heading, with the tank in the middle of the picture and no
 * look-ahead, and the slide moves only the eye's distance and the lens, as
 * it does without it. The top pitch (scene3dCameraSetTopPitch) is not used.
 * A look round and a camera moved off the tank work as they do without it.
 * The change either way is eased over the next updates. */
void scene3dCameraSetTopDown(Scene3dCamera *cam, bool topDown);

/* How far below the horizon the camera looks at slide 1, in degrees, held to
 * SCENE3D_CAM_TOP_PITCH_MIN..SCENE3D_CAM_TOP_PITCH: 90 is straight down, less
 * a tilted picture from the same distance. The slide between moves to it as
 * it does to straight down. A look round may still bring the camera to
 * straight down. Takes effect at the next update or refresh. */
void scene3dCameraSetTopPitch(Scene3dCamera *cam, float degrees);

/* Smooths the turn of the camera to a new direction: behind a tank that has
 * turned, or to and from north as the slide passes SCENE3D_CAM_FOLLOW_UNTIL.
 * With a time of 0 the camera turns with the tank at once, and closes on a
 * larger change of direction (over SCENE3D_CAM_YAW_CARRY_MAX in one update)
 * at SCENE3D_CAM_YAW_RATE, quickest at the start. With a time above
 * SCENE3D_CAM_TURN_TIME_MIN it gathers speed and slows again, reaching the
 * direction in about that many seconds, so a short turn of the tank and back
 * hardly moves it and a tank that keeps turning is seen to turn in the
 * picture, the camera coming round after it. Held to
 * 0..SCENE3D_CAM_TURN_TIME_MAX. */
void scene3dCameraSetTurnTime(Scene3dCamera *cam, float seconds);

/* How the camera behind the tank picks its facing from the aim: a
 * Scene3dCamHeadingMode; anything out of range is
 * SCENE3D_CAM_HEADING_FOLLOW. Straight down, an item and a camera
 * off the tank are the same whatever the mode. A look round or a pan
 * left standing (rigSet) puts the camera on the tank's own aim until it is
 * back to none under FOLLOW and BUBBLE; under MANUAL the facing stays the
 * player's, with a look round on top of it. Under BUBBLE the bubble's own turn is the
 * smoothing, and the turn time (scene3dCameraSetTurnTime) is not used. */
void scene3dCameraSetHeadingMode(Scene3dCamera *cam, int mode);

/* Manual: the facing eases back to behind the aim, at the rate a look let
 * go eases back (SCENE3D_CAM_LOOK_RETURN_RATE), and stays the player's
 * from there. Nothing in the other modes. */
void scene3dCameraManualToAim(Scene3dCamera *cam);
/* Manual: whether the facing is the player's own and away from behind the
 * aim, or on its way back there. Once the facing has been sent back
 * (scene3dCameraManualToAim) the tank turning under it does not count until
 * the player turns the camera again, so a press of the follow key brings it
 * back and the next lets the camera go, as in the other modes. False in the
 * other modes. */
bool scene3dCameraManualOffAim(const Scene3dCamera *cam);
/* Manual: the player's facing is forgotten, for a new game: the next update
 * in Manual takes it again, behind the aim for a camera not yet placed. The
 * mode itself stays. */
void scene3dCameraManualForget(Scene3dCamera *cam);

/* Bubble, alone: starts it on the tank at (x, z), the camera facing yaw. */
void scene3dCameraBubbleReset(Scene3dCamBubble *b, float x, float z,
                              float yaw);
/* Bubble, one update of dt seconds with the tank at (x, z) aiming aim. In
 * the bubble nothing moves. On the edge the centre is dragged so the tank
 * stays on it. Pushing out at SCENE3D_CAM_BUBBLE_POP_SPEED or more, with
 * the aim at least SCENE3D_CAM_BUBBLE_POP_MIN_TURN_DEG from the camera's
 * facing, pops it, in any direction: the bubble starts again on the tank
 * and the camera swings to face the aim over SCENE3D_CAM_BUBBLE_POP_EASE_MS
 * (a half turn goes round the side the tank is on). A soft push toward the
 * camera zooms out. A bubble not valid, or a tank more than
 * SCENE3D_CAM_BUBBLE_JUMP outside it, starts again on the tank. */
void scene3dCameraBubbleStep(Scene3dCamBubble *b, float x, float z,
                             float aim, float dt);
/* Bubble: the camera's facing and the point it is fixed to as they stand,
 * part way through any swing. Any pointer may be NULL. */
void scene3dCameraBubbleView(const Scene3dCamBubble *b, float *yaw,
                             float *x, float *z);

/* The point on the ground the camera looks at as it stands, the shake left
 * out: its focus with the rig's look-ahead along the way it faces. */
void scene3dCameraLookedAt(const Scene3dCamera *cam, float point[3]);

/* A move of the camera over the ground, given in the picture's own terms:
 * `across` squares to the right of the way it looks and `ahead` squares
 * further from it, for a camera looking along `yaw` (radians clockwise from
 * north). Gives the move in map squares, x east and y south. */
void scene3dCameraGroundMove(float yaw, float across, float ahead, float *dx,
                             float *dy);

/* The player's camera rig on the tank: where the camera stands from the
 * tank and the way it looks, all in the tank's own frame, so the camera
 * keeps it as the tank drives and turns.
 *   yaw, pitch   the look round on top of the rig's own way, radians
 *                (Scene3dCamera.lookYaw and lookPitch)
 *   across       squares to the camera's right
 *   ahead        squares the way the camera faces along the ground
 *   up           squares straight up
 * The slide and the zoom set how far off the eye stands; this is the rest.
 * All zero is the rig's own place behind the tank. */
typedef struct Scene3dCamRig {
  float yaw, pitch;
  float across, ahead, up;
} Scene3dCamRig;

/* How far above the ground the eye is kept, in squares, and the lowest and
 * highest the rig's own up may go. */
#define SCENE3D_CAM_GROUND_CLEAR  0.4f
#define SCENE3D_CAM_RIG_UP_MIN    (-2.0f)
#define SCENE3D_CAM_RIG_UP_MAX    40.0f

/* Moves the eye and what it looks at together by the rig's offset:
 * `across` and `ahead` turned with the camera's own facing (cam->yaw),
 * `up` straight up. Keeps the distance, pitch and facing, and works the
 * matrices out again. */
void scene3dCameraShift(Scene3dCamera *cam, float across, float ahead,
                        float up);

/* Keeps the eye at least SCENE3D_CAM_GROUND_CLEAR above `groundY`, the
 * ground under it, by raising eye and target together. Returns whether it
 * had to. */
bool scene3dCameraKeepAbove(Scene3dCamera *cam, float groundY);

/* How many squares of ground the picture is tall where the camera looks, as
 * the camera stands: what a move over the ground is measured against, so that
 * one keeps the same pace across the picture at any height or zoom. */
float scene3dCameraGroundSpan(const Scene3dCamera *cam);

/* How much of the tank's heading the camera takes at this slide: 1 below
 * SCENE3D_CAM_FOLLOW_UNTIL, 0 from there up, and nothing between. */
float scene3dCameraFollowWeight(float slide);

/* Moves the camera towards where the tank at world (x, y, z), facing
 * `heading`, puts it, by dt seconds' worth, and works the matrices out.
 * The first update, a dt of 0 or less, and a jump of more than
 * SCENE3D_CAM_CUT_DISTANCE all put the camera straight there.
 *
 * Two things come from the entity builder with no word from the caller. An
 * explosion near the player's tank shakes the camera (SCENE3D_CAM_SHAKE_*),
 * unless shakeOff is set. And for a moment after the player's own tank blows
 * up, the camera stays on the wreck whatever it is told to follow
 * (scene3dEntitiesSelfWreck), so long as it was there already, and unless
 * fireFollowed is set: then it goes with the fireball it is given, and
 * looks part of the way to the fireball's top half where it has one
 * (scene3dEntitiesTopHalfFrameIn), so both are in view. */
#define SCENE3D_CAM_SHAKE_RATE 4.5f   /* how fast a shake dies, per second */
#define SCENE3D_CAM_SHAKE_MOVE 0.011f /* the furthest the eye moves, for each
                                         square it stands from its target */
#define SCENE3D_CAM_SHAKE_MAX  0.22f  /* and the furthest in all, squares */
void scene3dCameraUpdate(Scene3dCamera *cam, float x, float y, float z,
                         float heading, float dt);

/* Works the matrices out again from the state as it stands, after a change
 * of slide or view size with no update in between. */
void scene3dCameraRefresh(Scene3dCamera *cam);

/* Moves the eye along its line of sight to `zoom` times the distance an
 * update or refresh put it at, and works the matrices out again from there:
 * below 1 nearer, above 1 further off. The near and far planes move out with
 * it so the ground stays inside them. Call it after each update or refresh;
 * a zoom of 1 changes nothing. */
void scene3dCameraZoom(Scene3dCamera *cam, float zoom);

/* How far the rig puts the eye from what it looks at, before any zoom, at
 * this slide (held to 0..1) for a view of this size in pixels: item is 0 for
 * a tank's framing and 1 for a thing that stands still (itemBlend). A view's
 * zoom is a multiple of this, so a host that keeps the eye where it is as the
 * slide changes scales its zoom by the old distance over the new. */
float scene3dCameraRigDistance(float slide, float item, float viewW,
                               float viewH);

/* Puts the camera straight above (x, z), looking straight down with north at
 * the top of the picture, with the lens it has at slide 1 and as far up as
 * shows `squares` squares of the plane y = ground across the picture's
 * shorter side, and works the matrices out from there. Slide, zoom, look
 * round, shake and the rest of the rig are left out of it; an update puts the
 * rig's own camera back. */
void scene3dCameraOverSquares(Scene3dCamera *cam, float x, float z,
                              float ground, float squares);

/* How far the eye stands from what it looks at at slide 1 with no zoom, for
 * a view of this size in pixels: far enough that SCENE3D_CAM_TOP_SPAN squares
 * fit across the shorter side. */
float scene3dCameraTopDistance(float viewW, float viewH);

/* Moves the camera, as an update and a zoom left it, `share` of the way
 * (0..1) to looking straight down with north up at the point (x, z) on the
 * ground, from `distance` above it, with the field of view of slide 1, and
 * works the matrices out again. The height of what it looks at stays the
 * height of the ground it follows. At a share of 1 that is all there is of
 * the rig, its look round and its shake: a picture of the ground as a map,
 * one square as wide as another, at any frame. A share of 0 or less changes
 * nothing. Call it after scene3dCameraZoom. */
void scene3dCameraTowardsTopDown(Scene3dCamera *cam, float share, float x,
                                 float z, float distance);

/* After scene3dCameraTowardsTopDown: a look round held now, or on its way
 * back to none (lookHeld, or not lookStay), turns the camera from there
 * about the point it looks at, at the same distance, `share` of it; the
 * pitch is kept between SCENE3D_CAM_LOOK_MIN_PITCH and straight down. A
 * look let go to stay is left out, and so is everything at a share of 0. */
void scene3dCameraLookFromTopDown(Scene3dCamera *cam, float share);

/* The rungs the player's zoom steps along, as how much nearer the eye is than
 * the rig puts it: SCENE3D_CAM_ZOOM_RUNGS of them, from furthest to nearest
 * (scene3dCameraZoomRung). A view's zoom (scene3dViewSetZoom) is the inverse:
 * a rung of 2 is a zoom of 0.5. Nearest is held back to
 * SCENE3D_CAM_ZOOM_CHASE_NEAREST below SCENE3D_CAM_ZOOM_CHASE_UNTIL, behind the
 * tank, where the eye at half its distance would stand over the tank itself. */
#define SCENE3D_CAM_ZOOM_RUNGS         5
#define SCENE3D_CAM_ZOOM_CHASE_NEAREST 1.5f
#define SCENE3D_CAM_ZOOM_CHASE_UNTIL   0.35f
float scene3dCameraZoomRung(int rung);

/* The nearest a camera at this slide may be brought, as a rung's value. */
float scene3dCameraZoomNearest(float slide);

/* The zoom a view is drawn at for the player's chosen zoom at this slide:
 * the rung nearest the choice, held to what the slide allows. */
float scene3dCameraZoomAllowed(float zoom, float slide);

/* The zoom `steps` rungs nearer than the one zoom is drawn at at this slide
 * (further for a negative count), held to the ends and to what the slide
 * allows. */
float scene3dCameraZoomStep(float zoom, int steps, float slide);

/* Little clouds drift on a level sheet SCENE3D_CAM_CLOUDS_HEIGHT squares
 * above the ground the camera looks at: under the eye when the camera is
 * slid far towards straight down, where they are seen from above with the
 * map between them. Sliding the camera back down brings the eye down
 * through the sheet, and below it the same clouds are overhead.
 * scene3dCameraCloudLevel is the sheet's height. scene3dCameraClouds is how
 * strongly they are drawn from above, 0..1: nothing with the eye at or
 * under the sheet, coming in over the first SCENE3D_CAM_CLOUDS_FADE squares
 * the eye stands above it, so that passing through is a thinning mist and
 * not a sheet cutting across the picture. scene3dCameraCloudsOverhead is
 * the same for the eye under the sheet: nothing at or above it, coming in
 * over the first SCENE3D_CAM_CLOUDS_FADE squares below it.
 * scene3dCameraCloudSize is how far apart the clouds are, in squares; each
 * is a part of that across.
 * scene3dCameraCloudsShare is how much of both a picture keeps, 0..1.
 * topDown is how far the picture is on its way to a 2D view's own, drawn
 * from straight down (0 not at all, 1 there): the clouds go as it comes.
 * windowed is a picture kept to the squares the classic view shows
 * (scene3dCameraOverSquares), which has none: the eye is only a few squares
 * above the sheet there, so one cloud would hide a large part of the few
 * squares the player is given to see. */
#define SCENE3D_CAM_CLOUDS_HEIGHT 20.0f
#define SCENE3D_CAM_CLOUDS_FADE   5.0f
#define SCENE3D_CAM_CLOUDS_SIZE   3.5f
float scene3dCameraClouds(const Scene3dCamera *cam);
float scene3dCameraCloudsOverhead(const Scene3dCamera *cam);
float scene3dCameraCloudLevel(const Scene3dCamera *cam);
float scene3dCameraCloudSize(void);
float scene3dCameraCloudsShare(float topDown, bool windowed);

/* The ray through view pixel (px, py), measured from the view's top left:
 * it starts on the near plane and dir is unit length. Both are worked out
 * from invViewProj, so they follow the matrices as they stand: a caller that
 * moves eye must work out view, viewProj and invViewProj again, and the ray
 * is then right for the picture those draw. */
void scene3dCameraRay(const Scene3dCamera *cam, float px, float py,
                      float origin[3], float dir[3]);

/* Where the ray through a pixel first meets the ground or a wall, and the
 * map square that is. With NULL heights the ground is the plane y = 0;
 * otherwise it is the height field of scene3d_ground.h. tops is what stands
 * on each square, tops[mx * 256 + my] height units above the square's own
 * height, or NULL for nothing: a ray that meets a wall's side or roof stops
 * there and picks the wall's square, not the ground behind it. False when
 * the ray meets nothing or meets it off the map. hit and the square pointers
 * may each be NULL. */
bool scene3dCameraPickSurface(const Scene3dCamera *cam, float px, float py,
                              const uint8_t *heights, const uint8_t *tops,
                              float hit[3], int *mapX, int *mapY);

/* The same against the walls of the camera's own ground:
 * scene3dCameraPickSurface with scene3dGroundTopsIn(cam->ground) from
 * scene3d_ground.h, which is nothing until scene3dGroundSync has run. Both
 * read the ground's height from cam->ground as well. */
bool scene3dCameraPickGround(const Scene3dCamera *cam, float px, float py,
                             const uint8_t *heights, float hit[3], int *mapX,
                             int *mapY);

/* Where a world point is drawn in the view, in pixels from its top left. False
 * for a point behind the camera; a point in front but outside the view
 * returns true with coordinates outside 0..viewW, 0..viewH. */
bool scene3dCameraWorldToScreen(const Scene3dCamera *cam, const float world[3],
                                float *sx, float *sy);

/* What a model's own motion is, beside where it stands: four numbers the
 * drawer hands to the vertex shader with the draw. */
#define SCENE3D_ANIM_TRACK_LEFT  0 /* how far the left track has run, as
                                      scene3dAnimTrack packs it */
#define SCENE3D_ANIM_TRACK_RIGHT 1
#define SCENE3D_ANIM_RECOIL      2 /* 1 as the gun fires, back to 0 */
#define SCENE3D_ANIM_BOW_WAVE    3 /* 0 for a boat lying still, 1 at speed */
#define SCENE3D_ANIM_COUNT       4

/* A track's place in its run and how blurred its links are, as one number:
 * `links` is how many links have gone by (any size, either sign) and `blur`
 * is 0 for links drawn sharp to 1 for a track too fast to show them. */
float scene3dAnimTrack(float links, float blur);

/* Links to a square round a track: the built-in tank's, the shader's and
 * the entity builder's. */
#define SCENE3D_TRACK_LINKS_PER_SQUARE 12.0

/* How far a textured track's coordinates are moved after `links` links have
 * gone by (Scene3dPlacement.trackLinks), for a model whose coordinates move
 * advance[0] in u and advance[1] in v for each square round the loop
 * (scene3dGltfTrackAdvance): the links run round the loop as far as the
 * built-in's do. Each of shift's two is wrapped into 0..1, a whole number
 * of repeats of the image being nothing, and worked in double so that a
 * long run loses nothing. */
void scene3dTrackShift(const float advance[2], double links, float shift[2]);

/* Puts a draw's motion into the bottom row of the matrix that places it,
 * which is otherwise 0 0 0 1, and takes it out again leaving that row as it
 * should be. A matrix nobody put any into gives four zeroes. */
void scene3dMatSetAnim(float m[16], const float anim[SCENE3D_ANIM_COUNT]);
void scene3dMatTakeAnim(float m[16], float anim[SCENE3D_ANIM_COUNT]);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_CAMERA_H */
