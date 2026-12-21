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
 *Filename:      scene3d_camera.c
 *Purpose:
 *  The 3D view's matrix arithmetic and its camera rig. See
 *  scene3d_camera.h.
 *
 *  Matrices: column-major 4x4, with the model matrix that
 *  places a thing by position and heading.
 *  The rig: one camera that slides from a chase view behind
 *  the tank to straight down, eased towards where it is told
 *  to be, shaken by explosions and held on the player's own
 *  wreck for a moment, both asked of the entity builder.
 *  Picking: the ray through a pixel, stepped along until it
 *  meets the ground or a wall of the camera's own record of
 *  the ground, and a world point's place in the view.
 *  Last, the helpers that pack a draw's motion (tracks,
 *  recoil, bow wave) into the bottom row of a model matrix
 *  and take it out again.
 *********************************************************/

#include "scene3d_camera.h"

#include "scene3d_entities.h"

#include <math.h>
#include <string.h>

#include "scene3d_ground.h"

#define PI_F      3.14159265359f
#define TWO_PI_F  6.28318530718f
#define DEG_TO_RAD (PI_F / 180.0f)

/* How far apart the samples are when a ray is walked over a height field,
 * and the tallest the field can be. */
#define PICK_STEP       0.25f
#define PICK_MAX_HEIGHT (255.0f * SCENE3D_HEIGHT_STEP)

/* ---- vectors ---- */

static float dot3(const float a[3], const float b[3]) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(float out[3], const float a[3], const float b[3]) {
  out[0] = a[1] * b[2] - a[2] * b[1];
  out[1] = a[2] * b[0] - a[0] * b[2];
  out[2] = a[0] * b[1] - a[1] * b[0];
}

static void normalise3(float v[3]) {
  float len = sqrtf(dot3(v, v));
  if (len < 1e-12f) return;
  v[0] /= len;
  v[1] /= len;
  v[2] /= len;
}

static float lerp(float a, float b, float t) {
  return a + (b - a) * t;
}

/* An angle brought into -pi..pi. */
static float wrapPi(float a) {
  a = fmodf(a + PI_F, TWO_PI_F);
  if (a < 0.0f) a += TWO_PI_F;
  return a - PI_F;
}

/* ---- matrices ---- */

void scene3dMatIdentity(float out[16]) {
  memset(out, 0, 16 * sizeof(float));
  out[0] = out[5] = out[10] = out[15] = 1.0f;
}

void scene3dMatMul(float out[16], const float a[16], const float b[16]) {
  float r[16];
  int col, row;
  for (col = 0; col < 4; col++) {
    for (row = 0; row < 4; row++) {
      r[col * 4 + row] = a[0 * 4 + row] * b[col * 4 + 0] +
                         a[1 * 4 + row] * b[col * 4 + 1] +
                         a[2 * 4 + row] * b[col * 4 + 2] +
                         a[3 * 4 + row] * b[col * 4 + 3];
    }
  }
  memcpy(out, r, sizeof(r));
}

void scene3dMatPerspective(float out[16], float fovY, float aspect,
                           float nearZ, float farZ) {
  float f = 1.0f / tanf(fovY * 0.5f);
  memset(out, 0, 16 * sizeof(float));
  out[0] = f / aspect;
  out[5] = f;
  out[10] = farZ / (nearZ - farZ);
  out[11] = -1.0f;
  out[14] = nearZ * farZ / (nearZ - farZ);
}

void scene3dMatLookAt(float out[16], const float eye[3], const float target[3],
                      const float up[3]) {
  float f[3], s[3], u[3];
  f[0] = target[0] - eye[0];
  f[1] = target[1] - eye[1];
  f[2] = target[2] - eye[2];
  normalise3(f);
  cross3(s, f, up);
  normalise3(s);
  cross3(u, s, f);

  out[0] = s[0];
  out[1] = u[0];
  out[2] = -f[0];
  out[3] = 0.0f;
  out[4] = s[1];
  out[5] = u[1];
  out[6] = -f[1];
  out[7] = 0.0f;
  out[8] = s[2];
  out[9] = u[2];
  out[10] = -f[2];
  out[11] = 0.0f;
  out[12] = -dot3(s, eye);
  out[13] = -dot3(u, eye);
  out[14] = dot3(f, eye);
  out[15] = 1.0f;
}

bool scene3dMatInvert(float out[16], const float m[16]) {
  double a[16], inv[16], det;
  int i;

  for (i = 0; i < 16; i++) a[i] = (double)m[i];

  inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] +
           a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
  inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] -
           a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
  inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] +
           a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
  inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] -
            a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
  inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] -
           a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
  inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] +
           a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
  inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] -
           a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
  inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] +
            a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
  inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] +
           a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
  inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] -
           a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
  inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] +
            a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
  inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] -
            a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
  inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] -
           a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
  inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] +
           a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
  inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] -
            a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
  inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] +
            a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

  det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
  if (fabs(det) < 1e-30) return false;
  det = 1.0 / det;
  for (i = 0; i < 16; i++) out[i] = (float)(inv[i] * det);
  return true;
}

void scene3dMatModel(float out[16], float x, float y, float z, float heading,
                     float scale) {
  const float c = cosf(heading), s = sinf(heading);
  out[0] = c * scale;
  out[1] = 0.0f;
  out[2] = s * scale;
  out[3] = 0.0f;
  out[4] = 0.0f;
  out[5] = scale;
  out[6] = 0.0f;
  out[7] = 0.0f;
  out[8] = -s * scale;
  out[9] = 0.0f;
  out[10] = c * scale;
  out[11] = 0.0f;
  out[12] = x;
  out[13] = y;
  out[14] = z;
  out[15] = 1.0f;
}

void scene3dMatTransform(float out[4], const float m[16], float x, float y,
                         float z, float w) {
  float r[4];
  int row;
  for (row = 0; row < 4; row++) {
    r[row] = m[row] * x + m[4 + row] * y + m[8 + row] * z + m[12 + row] * w;
  }
  memcpy(out, r, sizeof(r));
}

/* ---- the camera rig ---- */

void scene3dCameraInit(Scene3dCamera *cam) {
  memset(cam, 0, sizeof(*cam));
  cam->viewW = 1280.0f;
  cam->viewH = 720.0f;
  scene3dCameraRefresh(cam);
}

void scene3dCameraSetViewport(Scene3dCamera *cam, float width, float height) {
  cam->viewW = width < 1.0f ? 1.0f : width;
  cam->viewH = height < 1.0f ? 1.0f : height;
}

void scene3dCameraSetSlide(Scene3dCamera *cam, float slide) {
  if (!(slide > 0.0f)) slide = 0.0f;
  if (slide > 1.0f) slide = 1.0f;
  cam->slide = slide;
}

void scene3dCameraLookHold(Scene3dCamera *cam, bool held) {
  if (cam->lookHeld && !held) {
    /* However many times round it was taken, it goes back the short way. */
    cam->lookYaw = wrapPi(cam->lookYaw);
  }
  if (cam->lookHeld != held) cam->lookTurned = false;
  cam->lookHeld = held;
}

void scene3dCameraLookBy(Scene3dCamera *cam, float yaw, float pitch) {
  if (!cam->lookHeld || !isfinite(yaw) || !isfinite(pitch)) return;
  cam->lookYaw = wrapPi(cam->lookYaw + yaw);
  cam->lookPitch += pitch;
  cam->lookTurned = true;
  /* Manual: the player turning the camera again moves it off behind the
     aim, so the follow key brings it back once more
     (scene3dCameraManualOffAim). */
  if (yaw != 0.0f || pitch != 0.0f) cam->manualBack = false;
}

void scene3dCameraLookKeep(Scene3dCamera *cam, bool keep) {
  if (cam->lookKeep && !keep) {
    /* Kept through any number of turns, it goes back the short way. */
    cam->lookYaw = wrapPi(cam->lookYaw);
  }
  cam->lookKeep = keep;
}

void scene3dCameraLookStay(Scene3dCamera *cam, bool stay) {
  if (cam->lookStay && !stay) cam->lookYaw = wrapPi(cam->lookYaw);
  cam->lookStay = stay;
}

void scene3dCameraSetOffTank(Scene3dCamera *cam, bool off) {
  if (off && !cam->offTank) {
    /* What the camera looks at becomes what it is on, with no look-ahead
       left to add: the picture stays as it was. */
    float at[3];
    scene3dCameraLookedAt(cam, at);
    cam->focus[0] = at[0];
    cam->focus[2] = at[2];
    cam->offBlend = 1.0f;
  }
  cam->offTank = off;
}

float scene3dCameraRigFov(float slide) {
  if (!(slide > 0.0f)) slide = 0.0f;
  if (slide > 1.0f) slide = 1.0f;
  return lerp(SCENE3D_CAM_CHASE_FOV, SCENE3D_CAM_TOP_FOV,
              powf(slide, SCENE3D_CAM_FOV_EASE)) *
         DEG_TO_RAD;
}

void scene3dCameraHoldFov(Scene3dCamera *cam, float fov) {
  cam->heldFov = fov > 0.0f && isfinite(fov) ? fov : 0.0f;
}

void scene3dCameraSetTopDown(Scene3dCamera *cam, bool topDown) {
  cam->topDown = topDown;
}

void scene3dCameraSetHeadingMode(Scene3dCamera *cam, int mode) {
  if (mode < 0 || mode >= SCENE3D_CAM_HEADING_COUNT) {
    mode = SCENE3D_CAM_HEADING_FOLLOW;
  }
  if (mode != cam->headingMode) {
    cam->bubble.valid = false;
    cam->manualValid = false;
    cam->manualToAim = false;
    cam->manualBack = false;
    cam->manualAside = false;
  }
  cam->headingMode = mode;
}

/* ---- Bubble ---- */

void scene3dCameraBubbleReset(Scene3dCamBubble *b, float x, float z,
                              float yaw) {
  memset(b, 0, sizeof(*b));
  b->valid = true;
  b->cx = b->fromX = b->lastX = x;
  b->cz = b->fromZ = b->lastZ = z;
  b->yaw = b->fromYaw = isfinite(yaw) ? wrapPi(yaw) : 0.0f;
  b->easeT = 1.0f;
  b->zoom = 1.0f;
}

/* How far through a pop's swing, eased out: a cubic, quickest at the
 * start. */
static float bubbleEase(const Scene3dCamBubble *b) {
  float u = 1.0f - b->easeT;
  return 1.0f - u * u * u;
}

void scene3dCameraBubbleView(const Scene3dCamBubble *b, float *yaw, float *x,
                             float *z) {
  float e = bubbleEase(b);
  if (yaw != NULL) *yaw = wrapPi(b->fromYaw + b->turn * e);
  if (x != NULL) *x = lerp(b->fromX, b->cx, e);
  if (z != NULL) *z = lerp(b->fromZ, b->cz, e);
}

void scene3dCameraBubbleStep(Scene3dCamBubble *b, float x, float z,
                             float aim, float dt) {
  const float r = SCENE3D_CAM_BUBBLE_RADIUS;
  float dx, dz, dist, fx, fz, out = 0.0f, fwd;
  if (!isfinite(x) || !isfinite(z)) return;
  if (!isfinite(aim)) aim = b->valid ? b->yaw : 0.0f;
  dx = x - b->cx;
  dz = z - b->cz;
  dist = sqrtf(dx * dx + dz * dz);
  /* Not started, or the tank is somewhere else at once (a respawn, a
     teleport): start again on it, facing its aim, with no swing. */
  if (!b->valid || !isfinite(dist) || dist > r + SCENE3D_CAM_BUBBLE_JUMP) {
    scene3dCameraBubbleReset(b, x, z, aim);
    return;
  }
  b->popped = false;
  b->pushing = false;
  if (!(dt > 0.0f)) {
    b->lastX = x;
    b->lastZ = z;
    return;
  }
  /* The tank's velocity, smoothed: the frames come at another rate from
     the game's moves, so one frame's step is not to be trusted alone. */
  {
    float a = 1.0f - expf(-dt / SCENE3D_CAM_BUBBLE_VEL_TAU);
    b->vx += ((x - b->lastX) / dt - b->vx) * a;
    b->vz += ((z - b->lastZ) / dt - b->vz) * a;
  }
  b->lastX = x;
  b->lastZ = z;
  if (b->easeT < 1.0f) {
    b->easeT += dt * 1000.0f / SCENE3D_CAM_BUBBLE_POP_EASE_MS;
    if (b->easeT > 1.0f) b->easeT = 1.0f;
  }
  /* Ahead on the ground, the way the camera faces. */
  fx = sinf(b->yaw);
  fz = -cosf(b->yaw);
  if (dist > r) {
    /* On the edge, pushing: the bubble is dragged so the tank stays on
       it. nx, nz is the edge's outward direction where the tank is. */
    const float nx = dx / dist, nz = dz / dist;
    b->cx += nx * (dist - r);
    b->cz += nz * (dist - r);
    out = b->vx * nx + b->vz * nz;
    if (out < 0.0f) out = 0.0f;
    b->pushing = true;
    if (out >= SCENE3D_CAM_BUBBLE_POP_SPEED &&
        fabsf(wrapPi(aim - b->yaw)) >=
            SCENE3D_CAM_BUBBLE_POP_MIN_TURN_DEG * DEG_TO_RAD) {
      /* Popped: the bubble starts again on the tank, and the camera swings
         from where it is now round to behind the aim. */
      float nowYaw, nowX, nowZ, turn;
      scene3dCameraBubbleView(b, &nowYaw, &nowX, &nowZ);
      turn = wrapPi(aim - nowYaw);
      if (fabsf(turn) > PI_F - 20.0f * DEG_TO_RAD) {
        /* Near enough a half turn: round the side the tank is on (its
           offset to the camera's right, cos/sin of the facing), the right
           if straight behind. */
        float side = (x - nowX) * cosf(nowYaw) + (z - nowZ) * sinf(nowYaw);
        float mag = 2.0f * PI_F - fabsf(turn);
        if (side >= 0.0f) {
          if (turn < 0.0f) turn = mag;
        } else if (turn > 0.0f) {
          turn = -mag;
        }
      }
      b->fromYaw = nowYaw;
      b->fromX = nowX;
      b->fromZ = nowZ;
      b->turn = turn;
      b->yaw = wrapPi(nowYaw + turn);
      b->easeT = 0.0f;
      b->cx = x;
      b->cz = z;
      b->popped = true;
      b->zoomHeld = false;
    } else if (nx * fx + nz * fz < -SCENE3D_CAM_BUBBLE_BACK_COS &&
               out >= SCENE3D_CAM_BUBBLE_ZOOM_PUSH_MIN) {
      /* A soft push toward the camera: out, for more to see. */
      b->zoomHeld = true;
    }
  }
  /* The tank going forward again, away from the camera: back in. */
  fwd = b->vx * fx + b->vz * fz;
  if (!b->popped && b->zoomHeld && fwd >= SCENE3D_CAM_BUBBLE_RECOVER_SPEED) {
    b->zoomHeld = false;
  }
  {
    const bool outward = b->zoomHeld;
    const float want = outward ? 1.0f + SCENE3D_CAM_BUBBLE_ZOOM_OUT : 1.0f;
    const float tau = outward ? SCENE3D_CAM_BUBBLE_ZOOM_OUT_TAU
                              : SCENE3D_CAM_BUBBLE_ZOOM_IN_TAU;
    b->zoom += (want - b->zoom) * (1.0f - expf(-dt / tau));
    if (fabsf(b->zoom - want) < 0.001f) b->zoom = want;
  }
}

/* Bubble, in the rig: the facing, and the point the camera is fixed to
 * given back in x and z. */
static float bubbleFacing(Scene3dCamera *cam, float *x, float *z, float aim,
                          float dt) {
  float yaw;
  if (!cam->bubble.valid) {
    /* Started from where the camera faces now, if it is placed near, so
       taking this mode up does not swing it; a camera that is about to cut
       to the tank (a respawn) starts behind its aim. */
    const float fx = *x - cam->focus[0], fz = *z - cam->focus[2];
    const bool close = cam->placed && fx * fx + fz * fz <=
                                         SCENE3D_CAM_CUT_DISTANCE *
                                             SCENE3D_CAM_CUT_DISTANCE;
    scene3dCameraBubbleReset(&cam->bubble, *x, *z,
                             close ? cam->followYaw : aim);
  } else {
    scene3dCameraBubbleStep(&cam->bubble, *x, *z, aim, dt);
  }
  scene3dCameraBubbleView(&cam->bubble, &yaw, x, z);
  return yaw;
}

/* ---- Manual ---- */

void scene3dCameraManualToAim(Scene3dCamera *cam) {
  if (cam->headingMode == SCENE3D_CAM_HEADING_MANUAL && cam->manualValid) {
    cam->manualToAim = true;
    cam->manualBack = true;
  }
}

bool scene3dCameraManualOffAim(const Scene3dCamera *cam) {
  return cam->headingMode == SCENE3D_CAM_HEADING_MANUAL && cam->manualValid &&
         (cam->manualToAim ||
          (!cam->manualBack &&
           wrapPi(cam->manualYaw - cam->manualAim) != 0.0f));
}

void scene3dCameraManualForget(Scene3dCamera *cam) {
  cam->manualValid = false;
  cam->manualToAim = false;
  cam->manualBack = false;
  cam->manualAside = false;
}

/* Manual, in the rig: the player's facing. Taken from where the camera
   faces now when the mode is first used, so choosing it does not swing the
   camera; behind the aim if the camera has not been placed. */
static float manualFacing(Scene3dCamera *cam, float aim, float dt) {
  aim = wrapPi(aim);
  cam->manualAim = aim;
  if (!cam->manualValid) {
    cam->manualYaw = cam->placed ? cam->followYaw : aim;
    cam->manualValid = true;
    cam->manualBack = false;
    cam->manualAside = false;
  }
  if (cam->manualToAim) {
    /* Back to behind the aim as a look let go goes back, and exactly there
       at the end. */
    float gap = wrapPi(cam->manualYaw - aim);
    if (dt > 0.0f) gap *= expf(-SCENE3D_CAM_LOOK_RETURN_RATE * dt);
    if (fabsf(gap) < 0.0005f) {
      gap = 0.0f;
      cam->manualToAim = false;
    }
    cam->manualYaw = wrapPi(aim + gap);
  }
  return cam->manualYaw;
}

void scene3dCameraSetTopPitch(Scene3dCamera *cam, float degrees) {
  if (!(degrees >= SCENE3D_CAM_TOP_PITCH_MIN)) {
    degrees = SCENE3D_CAM_TOP_PITCH_MIN;
  }
  if (degrees > SCENE3D_CAM_TOP_PITCH) degrees = SCENE3D_CAM_TOP_PITCH;
  cam->topPitch = degrees;
}

void scene3dCameraSetTurnTime(Scene3dCamera *cam, float seconds) {
  if (!(seconds > 0.0f)) seconds = 0.0f;
  if (seconds > SCENE3D_CAM_TURN_TIME_MAX) seconds = SCENE3D_CAM_TURN_TIME_MAX;
  if (seconds < SCENE3D_CAM_TURN_TIME_MIN) {
    /* No smoothing, and no speed left over from any there was. */
    seconds = 0.0f;
    cam->followYawRate = 0.0f;
  }
  cam->turnTime = seconds;
}

/* How far below the horizon the rig looks at slide 1, in degrees. */
static float rigTopPitch(const Scene3dCamera *cam) {
  return cam->topPitch > 0.0f ? cam->topPitch : SCENE3D_CAM_TOP_PITCH;
}

/* How far ahead of its focus, along the way it faces, the camera looks:
   less round a thing that stands still, and none off the tank. */
static float rigAhead(const Scene3dCamera *cam) {
  float ahead = lerp(SCENE3D_CAM_CHASE_LOOK_AHEAD, 0.0f, cam->slide) *
                (1.0f - cam->itemBlend);
  if (cam->offBlend > 0.0f) ahead *= 1.0f - cam->offBlend;
  if (cam->fireBlend > 0.0f) ahead *= 1.0f - cam->fireBlend;
  return ahead;
}

void scene3dCameraLookedAt(const Scene3dCamera *cam, float point[3]) {
  float ahead = rigAhead(cam);
  point[0] = cam->focus[0] + sinf(cam->yaw) * ahead;
  point[1] = cam->focus[1];
  point[2] = cam->focus[2] - cosf(cam->yaw) * ahead;
}

void scene3dCameraGroundMove(float yaw, float across, float ahead, float *dx,
                             float *dy) {
  /* Looking along yaw, ahead on the ground is (sin, -cos) and the right
     hand (cos, sin), with y running south. */
  const float c = cosf(yaw), s = sinf(yaw);
  if (dx != NULL) *dx = c * across + s * ahead;
  if (dy != NULL) *dy = s * across - c * ahead;
}

/* Works the view matrices out again after the eye and target have moved,
   with the rig's own up, as scene3dCameraZoom has it. */
static void cameraReLook(Scene3dCamera *cam) {
  const float cy = cosf(cam->yaw), sy = sinf(cam->yaw);
  const float cp = cosf(cam->pitch), sp = sinf(cam->pitch);
  const float up[3] = {sy * sp, cp, -cy * sp};
  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

void scene3dCameraShift(Scene3dCamera *cam, float across, float ahead,
                        float up) {
  float dx = 0.0f, dz = 0.0f;
  if (!isfinite(across) || !isfinite(ahead) || !isfinite(up) ||
      (across == 0.0f && ahead == 0.0f && up == 0.0f)) {
    return;
  }
  scene3dCameraGroundMove(cam->yaw, across, ahead, &dx, &dz);
  cam->eye[0] += dx;
  cam->eye[1] += up;
  cam->eye[2] += dz;
  cam->target[0] += dx;
  cam->target[1] += up;
  cam->target[2] += dz;
  cameraReLook(cam);
}

bool scene3dCameraKeepAbove(Scene3dCamera *cam, float groundY) {
  float lift;
  if (!isfinite(groundY)) return false;
  lift = groundY + SCENE3D_CAM_GROUND_CLEAR - cam->eye[1];
  if (!(lift > 0.0f)) return false;
  cam->eye[1] += lift;
  cam->target[1] += lift;
  cameraReLook(cam);
  return true;
}

float scene3dCameraGroundSpan(const Scene3dCamera *cam) {
  return 2.0f * cam->distance * tanf(cam->fovY * 0.5f);
}

float scene3dCameraFollowWeight(float slide) {
  /* All or nothing. A heading goes round a circle and a part of a heading
     does not: any rule that takes a fraction of it must jump somewhere. Half
     the heading, for one, would jump as the tank faced south. */
  return slide < SCENE3D_CAM_FOLLOW_UNTIL ? 1.0f : 0.0f;
}

/* The three directions of the view: right, up and forward. */
static void cameraAxes(const Scene3dCamera *cam, float right[3], float up[3],
                       float forward[3]) {
  const float cy = cosf(cam->yaw), sy = sinf(cam->yaw);
  const float cp = cosf(cam->pitch), sp = sinf(cam->pitch);
  right[0] = cy;
  right[1] = 0.0f;
  right[2] = sy;
  forward[0] = sy * cp;
  forward[1] = -sp;
  forward[2] = -cy * cp;
  cross3(up, right, forward);
}

void scene3dCameraRefresh(Scene3dCamera *cam) {
  const float s = cam->slide;
  const float aspect = cam->viewW / cam->viewH;
  float right[3], up[3], forward[3];
  float ahead;

  /* Each of these keeps near its chase value over the first half of the
     slide and does most of its moving at the end: the pull-out to the whole
     block is the last third. */
  const float pullOut = powf(s, SCENE3D_CAM_DISTANCE_EASE);
  /* Round a thing that stands still the low end of the slide is higher and
     further off, and looks straight at it. */
  const float item = cam->itemBlend;
  cam->pitch = lerp(lerp(SCENE3D_CAM_CHASE_PITCH, SCENE3D_CAM_ITEM_PITCH, item),
                    rigTopPitch(cam), powf(s, SCENE3D_CAM_PITCH_EASE)) *
               DEG_TO_RAD;
  /* Straight down kept: the slide moves the eye nearer or further, and the
     pitch stays at the top whatever it is. */
  if (cam->topDownBlend > 0.0f) {
    cam->pitch = lerp(cam->pitch, SCENE3D_CAM_TOP_PITCH * DEG_TO_RAD,
                      cam->topDownBlend);
  }
  /* A look round goes on top of the rig's own direction. With none, yaw and
     pitch are the rig's to the last bit. Straight down kept, a look let go
     that stays (lookStay) is not shown but is kept: the camera eases back to
     it when straight down is turned off. One held now, or one going back
     on its own, is shown in full. */
  const bool lookShown = cam->lookHeld || !cam->lookStay;
  const float lookShare = lookShown ? 1.0f : 1.0f - cam->topDownBlend;
  cam->yaw = cam->followYaw;
  if (cam->lookYaw != 0.0f && lookShare > 0.0f) {
    cam->yaw = wrapPi(cam->followYaw + cam->lookYaw * lookShare);
  }
  if (cam->lookPitch != 0.0f && lookShare > 0.0f) {
    const float low = SCENE3D_CAM_LOOK_MIN_PITCH * DEG_TO_RAD;
    const float high = SCENE3D_CAM_TOP_PITCH * DEG_TO_RAD;
    float pitch = cam->pitch + cam->lookPitch * lookShare;
    if (pitch < low) pitch = low;
    if (pitch > high) pitch = high;
    /* While a drag is held, or the look is going back, it keeps only what
       it could turn, so a drag back from either end moves the camera at
       once. Let go to stay, the look is kept as the player left it: a zoom
       that pushes the pitch to an end and back does not wear it away. */
    if (lookShown) {
      cam->lookPitch = pitch - cam->pitch;
    }
    cam->pitch = pitch;
  }
  cam->fovY = cam->heldFov > 0.0f ? cam->heldFov : scene3dCameraRigFov(s);
  if (cam->lens > 0.0f && cam->lens < 1.0f) cam->fovY *= cam->lens;
  cam->distance = scene3dCameraRigDistance(s, item, cam->viewW, cam->viewH);
  /* Bubble's zoom out on a backwards push: 1 at all other times. */
  if (cam->bubble.valid && cam->bubble.zoom > 1.0f) {
    cam->distance *= cam->bubble.zoom;
  }
  cam->nearZ = lerp(SCENE3D_CAM_NEAR_CHASE, SCENE3D_CAM_NEAR_TOP, pullOut);
  cam->farZ = SCENE3D_CAM_FAR;

  cameraAxes(cam, right, up, forward);
  ahead = rigAhead(cam);
  cam->target[0] = cam->focus[0] + sinf(cam->yaw) * ahead;
  cam->target[1] = cam->focus[1];
  cam->target[2] = cam->focus[2] - cosf(cam->yaw) * ahead;
  cam->eye[0] = cam->target[0] - forward[0] * cam->distance;
  cam->eye[1] = cam->target[1] - forward[1] * cam->distance;
  cam->eye[2] = cam->target[2] - forward[2] * cam->distance;
  if (cam->shake > 0.001f && !cam->shakeOff) {
    /* Across and up the picture, the two out of step, and the eye further
       than what it looks at so the picture turns a little as well. */
    float reach = cam->distance * SCENE3D_CAM_SHAKE_MOVE;
    float t = cam->shakeClock;
    float across, upward;
    int c;
    if (reach > SCENE3D_CAM_SHAKE_MAX) reach = SCENE3D_CAM_SHAKE_MAX;
    reach *= cam->shake > 1.0f ? 1.0f : cam->shake;
    across = reach * sinf(t * 53.0f);
    upward = reach * sinf(t * 67.0f + 1.3f);
    for (c = 0; c < 3; c++) {
      float off = right[c] * across + up[c] * upward;
      cam->eye[c] += off;
      cam->target[c] += off * 0.55f;
    }
  }

  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatPerspective(cam->proj, cam->fovY, aspect, cam->nearZ, cam->farZ);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

void scene3dCameraZoom(Scene3dCamera *cam, float zoom) {
  if (zoom > 0.999f && zoom < 1.001f) {
    return;
  }
  for (int c = 0; c < 3; c++) {
    cam->eye[c] = cam->target[c] + (cam->eye[c] - cam->target[c]) * zoom;
  }
  cam->distance *= zoom;
  if (zoom > 1.0f) {
    cam->farZ *= zoom;
    cam->nearZ *= zoom;
  }
  float aspect = cam->viewH > 0.0f ? cam->viewW / cam->viewH : 1.0f;
  scene3dMatPerspective(cam->proj, cam->fovY, aspect, cam->nearZ, cam->farZ);
  /* The rig's own up: square to its line of sight at every pitch, straight
   * down included. */
  const float cy = cosf(cam->yaw), sy = sinf(cam->yaw);
  const float cp = cosf(cam->pitch), sp = sinf(cam->pitch);
  const float up[3] = {sy * sp, cp, -cy * sp};
  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

float scene3dCameraRigDistance(float slide, float item, float viewW,
                               float viewH) {
  if (!(slide > 0.0f)) slide = 0.0f;
  if (slide > 1.0f) slide = 1.0f;
  if (!(item > 0.0f)) item = 0.0f;
  if (item > 1.0f) item = 1.0f;
  return lerp(lerp(SCENE3D_CAM_CHASE_DISTANCE, SCENE3D_CAM_ITEM_DISTANCE, item),
              scene3dCameraTopDistance(viewW, viewH),
              powf(slide, SCENE3D_CAM_DISTANCE_EASE));
}

/* Puts the camera straight above (x, z), `d` above the ground, looking
   straight down with north at the top through a lens of fovY radians, and
   works the matrices out. */
static void cameraStraightDown(Scene3dCamera *cam, float x, float z,
                               float ground, float d, float fovY) {
  cam->yaw = 0.0f;
  cam->pitch = SCENE3D_CAM_TOP_PITCH * DEG_TO_RAD;
  cam->fovY = fovY;
  cam->distance = d;
  /* The near plane keeps the share of the distance it has at the top of the
     rig, and the far one stays well past the ground. */
  cam->nearZ = d * SCENE3D_CAM_NEAR_TOP /
               scene3dCameraTopDistance(cam->viewW, cam->viewH);
  cam->farZ = SCENE3D_CAM_FAR;
  if (cam->farZ < d * 2.0f + 20.0f) cam->farZ = d * 2.0f + 20.0f;
  cam->target[0] = x;
  cam->target[1] = ground;
  cam->target[2] = z;
  cam->eye[0] = x;
  cam->eye[1] = ground + d;
  cam->eye[2] = z;
  /* North, which is towards smaller y on the map, at the top. */
  const float up[3] = {0.0f, 0.0f, -1.0f};
  float aspect = cam->viewH > 0.0f ? cam->viewW / cam->viewH : 1.0f;
  scene3dMatPerspective(cam->proj, cam->fovY, aspect, cam->nearZ, cam->farZ);
  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

void scene3dCameraOverSquares(Scene3dCamera *cam, float x, float z,
                              float ground, float squares) {
  if (!isfinite(x) || !isfinite(z) || !isfinite(ground) ||
      !(squares > 0.0f) || !isfinite(squares)) {
    return;
  }
  float fovY = SCENE3D_CAM_TOP_FOV * DEG_TO_RAD;
  /* The squares fit the shorter side: the height of a view as wide as it is
     tall or wider, the width of a taller one. */
  float d = (squares * 0.5f) / tanf(fovY * 0.5f);
  if (cam->viewW > 0.0f && cam->viewH > 0.0f && cam->viewW < cam->viewH) {
    d *= cam->viewH / cam->viewW;
  }
  cameraStraightDown(cam, x, z, ground, d, fovY);
}

float scene3dCameraTopDistance(float viewW, float viewH) {
  /* Far enough at the top that the span fits the view's shorter side. */
  float d = (SCENE3D_CAM_TOP_SPAN * 0.5f) /
            tanf(SCENE3D_CAM_TOP_FOV * DEG_TO_RAD * 0.5f);
  if (viewW > 0.0f && viewH > 0.0f && viewW < viewH) d *= viewH / viewW;
  return d;
}

/* Puts the eye `distance` back from the target along the camera's yaw and
   pitch and works the matrices out again. */
static void cameraAimAtTarget(Scene3dCamera *cam) {
  const float cy = cosf(cam->yaw), sy = sinf(cam->yaw);
  const float cp = cosf(cam->pitch), sp = sinf(cam->pitch);
  const float forward[3] = {sy * cp, -sp, -cy * cp};
  const float up[3] = {sy * sp, cp, -cy * sp};
  for (int c = 0; c < 3; c++) {
    cam->eye[c] = cam->target[c] - forward[c] * cam->distance;
  }
  float aspect = cam->viewH > 0.0f ? cam->viewW / cam->viewH : 1.0f;
  scene3dMatPerspective(cam->proj, cam->fovY, aspect, cam->nearZ, cam->farZ);
  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

void scene3dCameraTowardsTopDown(Scene3dCamera *cam, float share, float x,
                                 float z, float distance) {
  if (!(share > 0.0f) || !isfinite(x) || !isfinite(z) ||
      !(distance > 0.0f) || !isfinite(distance)) {
    return;
  }
  if (share > 1.0f) share = 1.0f;
  /* What it looks at slides over the ground to (x, z) at the height of the
     ground it follows, which leaves the shake out by the end. */
  float target[3] = {cam->target[0] + (x - cam->target[0]) * share,
                     cam->focus[1],
                     cam->target[2] + (z - cam->target[2]) * share};
  cam->yaw = wrapPi(cam->yaw + wrapPi(-cam->yaw) * share);
  cam->pitch += (SCENE3D_CAM_TOP_PITCH * DEG_TO_RAD - cam->pitch) * share;
  cam->fovY += (SCENE3D_CAM_TOP_FOV * DEG_TO_RAD - cam->fovY) * share;
  /* Height changes by the same factor each step of the way, so the picture
     grows or shrinks evenly rather than rushing at one end. */
  float from = cam->distance > 0.001f ? cam->distance : distance;
  cam->distance = from * powf(distance / from, share);
  /* The near plane keeps the share of the distance it has at the top of the
     rig; the far one stays well past the ground. */
  float clipAtTop = cam->distance * SCENE3D_CAM_NEAR_TOP /
                    scene3dCameraTopDistance(cam->viewW, cam->viewH);
  cam->nearZ += (clipAtTop - cam->nearZ) * share;
  if (cam->farZ < cam->distance * 2.0f + 20.0f) {
    cam->farZ = cam->distance * 2.0f + 20.0f;
  }

  for (int c = 0; c < 3; c++) {
    cam->target[c] = target[c];
  }
  cameraAimAtTarget(cam);
}

void scene3dCameraLookFromTopDown(Scene3dCamera *cam, float share) {
  if (!(share > 0.0f) || !isfinite(share)) {
    return;
  }
  if (share > 1.0f) share = 1.0f;
  const bool lookShown = cam->lookHeld || !cam->lookStay;
  if (!lookShown || (cam->lookYaw == 0.0f && cam->lookPitch == 0.0f)) {
    return;
  }
  const float low = SCENE3D_CAM_LOOK_MIN_PITCH * DEG_TO_RAD;
  const float high = SCENE3D_CAM_TOP_PITCH * DEG_TO_RAD;
  float pitch = cam->pitch + cam->lookPitch * share;
  if (pitch < low) pitch = low;
  if (pitch > high) pitch = high;
  cam->pitch = pitch;
  cam->yaw = wrapPi(cam->yaw + cam->lookYaw * share);
  cameraAimAtTarget(cam);
}

/* Furthest to nearest; the middle one is the rig's own distance. */
static const float kZoomRungs[SCENE3D_CAM_ZOOM_RUNGS] = {0.5f, 0.75f, 1.0f,
                                                         1.5f, 2.0f};

float scene3dCameraZoomRung(int rung) {
  if (rung < 0) rung = 0;
  if (rung >= SCENE3D_CAM_ZOOM_RUNGS) rung = SCENE3D_CAM_ZOOM_RUNGS - 1;
  return kZoomRungs[rung];
}

float scene3dCameraZoomNearest(float slide) {
  return slide < SCENE3D_CAM_ZOOM_CHASE_UNTIL
             ? SCENE3D_CAM_ZOOM_CHASE_NEAREST
             : kZoomRungs[SCENE3D_CAM_ZOOM_RUNGS - 1];
}

/* The rung nearest a zoom, as an index, held to what the slide allows. */
static int zoomRungAt(float zoom, float slide) {
  float nearest = scene3dCameraZoomNearest(slide);
  float want = zoom > 0.0f && isfinite(zoom) ? 1.0f / zoom : 1.0f;
  int best = 0, i;
  for (i = 1; i < SCENE3D_CAM_ZOOM_RUNGS; i++) {
    if (fabsf(kZoomRungs[i] - want) < fabsf(kZoomRungs[best] - want)) best = i;
  }
  while (best > 0 && kZoomRungs[best] > nearest + 1e-4f) best--;
  return best;
}

float scene3dCameraZoomAllowed(float zoom, float slide) {
  return 1.0f / kZoomRungs[zoomRungAt(zoom, slide)];
}

float scene3dCameraZoomStep(float zoom, int steps, float slide) {
  float nearest = scene3dCameraZoomNearest(slide);
  int rung = zoomRungAt(zoom, slide) + steps;
  if (rung < 0) rung = 0;
  if (rung >= SCENE3D_CAM_ZOOM_RUNGS) rung = SCENE3D_CAM_ZOOM_RUNGS - 1;
  while (rung > 0 && kZoomRungs[rung] > nearest + 1e-4f) rung--;
  return 1.0f / kZoomRungs[rung];
}

float scene3dCameraCloudLevel(const Scene3dCamera *cam) {
  return cam->target[1] + SCENE3D_CAM_CLOUDS_HEIGHT;
}

float scene3dCameraClouds(const Scene3dCamera *cam) {
  float t = (cam->eye[1] - scene3dCameraCloudLevel(cam)) /
            SCENE3D_CAM_CLOUDS_FADE;
  if (!(t > 0.0f)) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

float scene3dCameraCloudsOverhead(const Scene3dCamera *cam) {
  float t = (scene3dCameraCloudLevel(cam) - cam->eye[1]) /
            SCENE3D_CAM_CLOUDS_FADE;
  if (!(t > 0.0f)) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

float scene3dCameraCloudSize(void) {
  return SCENE3D_CAM_CLOUDS_SIZE;
}

float scene3dCameraCloudsShare(float topDown, bool windowed) {
  if (windowed) return 0.0f;
  if (!(topDown > 0.0f)) return 1.0f;
  return topDown < 1.0f ? 1.0f - topDown : 0.0f;
}

void scene3dCameraUpdate(Scene3dCamera *cam, float x, float y, float z,
                         float heading, float dt) {
  /* Behind a tank while the slide is low, and north up once it is past
     SCENE3D_CAM_FOLLOW_UNTIL or when what is watched faces no way at all.
     The turn from the one to the other is the same eased turn as any. */
  /* With straight down kept, a tank is watched as a thing with no heading
     is. */
  const bool still = cam->item || cam->topDown;
  float wantYaw = still ? 0.0f
                        : wrapPi(heading) *
                              scene3dCameraFollowWeight(cam->slide);
  /* The player's rig, a pan, a raise or a look round, is in the tank's own
     frame: the camera then stands on the tank and turns with its aim, and
     the rig's own way of facing (Bubble) waits until it is back to none.
     Manual is the exception: it keeps the player's facing with a rig or
     none, and does not turn with the aim. */
  const bool rigged = cam->rigSet || cam->lookYaw != 0.0f ||
                      cam->lookPitch != 0.0f;
  /* While the player is turning a look on the tank, the way the camera
     faces is theirs alone. */
  const bool lookHolds = cam->placed && cam->lookHeld && cam->lookTurned &&
                         !cam->offTank;
  const float lookFacing = cam->followYaw + cam->lookYaw;
  float dx, dy, dz, wreck[3], taken;
  bool cut, bubbled, manual, onWreck = false;

  /* A place or a heading that is not a number would stay in the camera for
     good, since nothing compares with it: the camera keeps what it had. */
  if (!isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(heading) ||
      !isfinite(dt)) {
    return;
  }
  /* Bubble (Scene3dCamHeadingMode), while the camera is behind the tank at
     all; its own turn is the smoothing. */
  bubbled = cam->headingMode == SCENE3D_CAM_HEADING_BUBBLE && !still &&
            !cam->offTank && !rigged &&
            scene3dCameraFollowWeight(cam->slide) > 0.0f &&
            !cam->fireFollowed;
  if (bubbled) {
    /* The camera is fixed to the bubble round the tank: it faces the
       bubble's way and stands on its centre, not on the tank. */
    wantYaw = bubbleFacing(cam, &x, &z, heading, dt);
  } else {
    cam->bubble.valid = false;
  }
  /* Manual (Scene3dCamHeadingMode), on the same terms, a rig or none: the
     player's facing, which never turns with the aim. */
  manual = cam->headingMode == SCENE3D_CAM_HEADING_MANUAL && !still &&
           !cam->offTank && scene3dCameraFollowWeight(cam->slide) > 0.0f &&
           !cam->fireFollowed;
  if (manual) {
    wantYaw = manualFacing(cam, heading, dt);
  } else if (cam->headingMode == SCENE3D_CAM_HEADING_MANUAL &&
             cam->manualValid) {
    /* Set aside for now: the way back to the player's facing is eased. */
    cam->manualAside = true;
  }
  /* Off the tank the heading given is the camera's own facing, at any
     slide. */
  if (cam->offTank && !cam->item) wantYaw = wrapPi(heading);
  taken = scene3dEntitiesTakeShakeIn(cam->entities);
  if (taken > cam->shake) cam->shake = taken;
  {
    float shakeDt = cam->shakeStepGiven ? cam->shakeStep : dt;
    if (shakeDt > 0.0f) {
      cam->shake *= expf(-SCENE3D_CAM_SHAKE_RATE * shakeDt);
      cam->shakeClock += shakeDt;
      if (cam->shakeClock > 600.0f) cam->shakeClock -= 600.0f;
    }
  }
  if (cam->placed && !cam->fireFollowed &&
      scene3dEntitiesSelfWreckIn(cam->entities, wreck, NULL)) {
    float wx = wreck[0] - cam->focus[0], wz = wreck[2] - cam->focus[2];
    if (wx * wx + wz * wz < 4.0f) {
      /* The player's tank has just blown up here: stay and look. */
      x = wreck[0];
      y = wreck[1];
      z = wreck[2];
      wantYaw = cam->followYaw;
      onWreck = true;
    }
  }
  if (cam->fireFollowed) {
    /* On the player's own fireball: framed to have its top half, thrown
       up ahead of it, in view as well. */
    float fire[3] = { x, y, z }, framed[3];
    scene3dEntitiesTopHalfFrameIn(cam->entities, fire, framed);
    x = framed[0];
    y = framed[1];
    z = framed[2];
  }
  dx = x - cam->focus[0];
  dy = y - cam->focus[1];
  dz = z - cam->focus[2];
  cut = !cam->placed || !(dt > 0.0f) ||
             dx * dx + dy * dy + dz * dz >
                 SCENE3D_CAM_CUT_DISTANCE * SCENE3D_CAM_CUT_DISTANCE;

  if (cut) {
    cam->focus[0] = x;
    cam->focus[1] = y;
    cam->focus[2] = z;
    cam->followYaw = wantYaw;
    cam->followYawRate = 0.0f;
    cam->wantYawLast = wantYaw;
    cam->itemBlend = still ? 1.0f : 0.0f;
    cam->topDownBlend = cam->topDown ? 1.0f : 0.0f;
    cam->offBlend = cam->offTank ? 1.0f : 0.0f;
    cam->fireBlend = cam->fireFollowed ? 1.0f : 0.0f;
    cam->placed = true;
    if (manual) cam->manualAside = false;
  } else {
    float move = 1.0f - expf(-SCENE3D_CAM_MOVE_RATE * dt);
    float turn = 1.0f - expf(-SCENE3D_CAM_YAW_RATE * dt);
    cam->focus[0] += dx * move;
    cam->focus[1] += dy * move;
    cam->focus[2] += dz * move;
    /* Turn the short way round. */
    if (manual && cam->manualAside) {
      /* Back to the player's facing from what had the camera (straight
         down, an item view, off the tank, the fireball, a high slide), at
         the rate a look let go eases back, and exactly there at the end. */
      float gap = wrapPi(cam->followYaw - wantYaw);
      gap *= expf(-SCENE3D_CAM_LOOK_RETURN_RATE * dt);
      /* While the player's wreck holds the camera the facing is held too,
         and is not yet the player's: the ease waits for the tank. */
      if (!onWreck && fabsf(gap) < 0.0005f) {
        gap = 0.0f;
        cam->manualAside = false;
      }
      cam->followYaw = wrapPi(wantYaw + gap);
      cam->followYawRate = 0.0f;
    } else if (bubbled || manual) {
      /* The bubble's own turn, or the player's facing, is the turn:
         followed exactly. */
      cam->followYaw = wantYaw;
      cam->followYawRate = 0.0f;
    } else if (cam->turnTime >= SCENE3D_CAM_TURN_TIME_MIN) {
      /* Smoothed: a spring that just fails to overshoot, stepped so that it
         holds steady at any frame time. It carries its speed from one update
         to the next, so the turn has no sudden start. */
      const float omega = 2.0f / cam->turnTime;
      const float k = omega * dt;
      const float decay =
          1.0f / (1.0f + k + 0.48f * k * k + 0.235f * k * k * k);
      const float gap = wrapPi(cam->followYaw - wantYaw);
      const float carry = (cam->followYawRate + omega * gap) * dt;
      cam->followYawRate = (cam->followYawRate - omega * carry) * decay;
      cam->followYaw = wrapPi(wantYaw + (gap + carry) * decay);
    } else {
      /* Not smoothed: the tank's own turning is followed at once, so the
         picture does not go on swinging after the tank has stopped; only
         what is left of a change of view is closed over a moment. */
      const float step = wrapPi(wantYaw - cam->wantYawLast);
      if (fabsf(step) <= SCENE3D_CAM_YAW_CARRY_MAX) {
        cam->followYaw = wrapPi(cam->followYaw + step);
      }
      cam->followYaw =
          wrapPi(cam->followYaw + wrapPi(wantYaw - cam->followYaw) * turn);
    }
    cam->itemBlend += ((still ? 1.0f : 0.0f) - cam->itemBlend) * turn;
    /* Exactly straight down, or exactly the rig's own, at the end. */
    cam->topDownBlend +=
        ((cam->topDown ? 1.0f : 0.0f) - cam->topDownBlend) * turn;
    if (cam->topDownBlend > 0.999f) cam->topDownBlend = 1.0f;
    if (cam->topDownBlend < 0.001f) cam->topDownBlend = 0.0f;
    cam->fireBlend += ((cam->fireFollowed ? 1.0f : 0.0f) - cam->fireBlend) *
                      turn;
    if (cam->offTank) {
      cam->offBlend = 1.0f;
    } else if (cam->offBlend > 0.0f) {
      /* Back on the tank: the look-ahead comes back in its own time, and
         exactly so at the end. */
      cam->offBlend -= cam->offBlend * turn;
      if (cam->offBlend < 0.001f) cam->offBlend = 0.0f;
    }
  }
  if (lookHolds && cam->followYaw + cam->lookYaw != lookFacing) {
    /* The rig underneath goes straight to where it is headed, so nothing is
       left to turn once the look is let go, and the look takes up the
       difference. */
    cam->followYaw = wantYaw;
    cam->followYawRate = 0.0f;
    cam->lookYaw = wrapPi(lookFacing - wantYaw);
  }
  cam->wantYawLast = wantYaw;
  if (!cam->lookHeld && !cam->lookKeep && !cam->lookStay &&
      (cam->lookYaw != 0.0f || cam->lookPitch != 0.0f)) {
    /* Let go: back to the rig's own direction, and exactly there at the
       end so the camera is the rig's again. */
    float back = dt > 0.0f ? expf(-SCENE3D_CAM_LOOK_RETURN_RATE * dt) : 0.0f;
    cam->lookYaw *= back;
    cam->lookPitch *= back;
    if (fabsf(cam->lookYaw) < 0.0005f) cam->lookYaw = 0.0f;
    if (fabsf(cam->lookPitch) < 0.0005f) cam->lookPitch = 0.0f;
  }
  scene3dCameraRefresh(cam);
}

void scene3dCameraRay(const Scene3dCamera *cam, float px, float py,
                      float origin[3], float dir[3]) {
  /* Both ends come from the matrices as they stand, not from the rig's
     pitch and yaw, so a caller that has moved the eye and worked the
     matrices out again still gets the ray through the pixel it drew. */
  const float nx = 2.0f * px / cam->viewW - 1.0f;
  const float ny = 1.0f - 2.0f * py / cam->viewH;
  float nearP[4], farP[4];
  int c;

  scene3dMatTransform(nearP, cam->invViewProj, nx, ny, 0.0f, 1.0f);
  scene3dMatTransform(farP, cam->invViewProj, nx, ny, 1.0f, 1.0f);
  if (fabsf(nearP[3]) < 1e-12f || fabsf(farP[3]) < 1e-12f) {
    /* No inverse to go by: the rig's own axes. */
    float right[3], up[3], forward[3];
    const float halfH = tanf(cam->fovY * 0.5f);
    const float halfW = halfH * (cam->viewW / cam->viewH);
    cameraAxes(cam, right, up, forward);
    for (c = 0; c < 3; c++) {
      origin[c] = cam->eye[c];
      dir[c] = forward[c] + right[c] * nx * halfW + up[c] * ny * halfH;
    }
    normalise3(dir);
    return;
  }
  for (c = 0; c < 3; c++) {
    origin[c] = nearP[c] / nearP[3];
    dir[c] = farP[c] / farP[3] - origin[c];
  }
  normalise3(dir);
}

/* The top of whatever stands at (x, z): the ground, or the roof of the wall
 * on that square. */
static float surfaceAt(const Scene3dCamera *cam, const uint8_t *heights,
                       const uint8_t *tops, float x, float z) {
  if (tops != NULL) {
    /* Compared as floats first: a number too big for an int, or none at
       all, is not converted. */
    int mx = x >= 0.0f && x < 256.0f ? (int)x : -1;
    int my = z >= 0.0f && z < 256.0f ? (int)z : -1;
    if (mx >= 0 && mx < 256 && my >= 0 && my < 256 && tops[mx * 256 + my] > 0) {
      float base = heights != NULL
                       ? (float)heights[mx * 256 + my] * SCENE3D_HEIGHT_STEP
                       : 0.0f;
      return base + (float)tops[mx * 256 + my] * SCENE3D_HEIGHT_STEP;
    }
  }
  return scene3dGroundHeightAtIn(cam->ground, heights, x, z);
}

/* The ray's height above the surface at distance t along it. */
static float aboveSurface(const Scene3dCamera *cam, const uint8_t *heights,
                          const uint8_t *tops, const float origin[3],
                          const float dir[3], float t) {
  return origin[1] + dir[1] * t -
         surfaceAt(cam, heights, tops, origin[0] + dir[0] * t,
                   origin[2] + dir[2] * t);
}

bool scene3dCameraPickSurface(const Scene3dCamera *cam, float px, float py,
                              const uint8_t *heights, const uint8_t *tops,
                              float hit[3], int *mapX, int *mapY) {
  float origin[3], dir[3];
  float t;
  int mx, my;

  scene3dCameraRay(cam, px, py, origin, dir);

  if (heights == NULL && tops == NULL) {
    if (dir[1] > -1e-6f) return false;
    t = -origin[1] / dir[1];
    if (t < 0.0f) return false;
  } else {
    /* Nothing is taller than this, so the search starts where the ray
       comes down to it. */
    float ceiling = (heights != NULL ? PICK_MAX_HEIGHT : 0.0f) +
                    (tops != NULL ? PICK_MAX_HEIGHT : 0.0f);
    float lo = 0.0f, hi, step;
    bool found = false;
    int i;
    if (origin[1] > ceiling) {
      if (dir[1] > -1e-6f) return false;
      lo = (ceiling - origin[1]) / dir[1];
    }
    if (aboveSurface(cam, heights, tops, origin, dir, lo) < 0.0f) return false;
    hi = lo;
    for (step = lo + PICK_STEP; step <= cam->farZ; step += PICK_STEP) {
      if (aboveSurface(cam, heights, tops, origin, dir, step) <= 0.0f) {
        hi = step;
        found = true;
        break;
      }
      lo = step;
    }
    if (!found) return false;
    /* Closing in from the far side leaves the point just inside whatever
       the ray met, so a wall's side picks the wall's own square. */
    for (i = 0; i < 20; i++) {
      float mid = (lo + hi) * 0.5f;
      if (aboveSurface(cam, heights, tops, origin, dir, mid) <= 0.0f) {
        hi = mid;
      } else {
        lo = mid;
      }
    }
    t = hi;
  }

  {
    float x = origin[0] + dir[0] * t;
    float y = origin[1] + dir[1] * t;
    float z = origin[2] + dir[2] * t;
    if (!(x >= 0.0f && x < 256.0f && z >= 0.0f && z < 256.0f)) return false;
    mx = (int)x;
    my = (int)z;
    if (hit != NULL) {
      hit[0] = x;
      hit[1] = y;
      hit[2] = z;
    }
  }
  if (mapX != NULL) *mapX = mx;
  if (mapY != NULL) *mapY = my;
  return true;
}

bool scene3dCameraPickGround(const Scene3dCamera *cam, float px, float py,
                             const uint8_t *heights, float hit[3], int *mapX,
                             int *mapY) {
  return scene3dCameraPickSurface(cam, px, py, heights,
                                  scene3dGroundTopsIn(cam->ground), hit, mapX,
                                  mapY);
}

bool scene3dCameraWorldToScreen(const Scene3dCamera *cam, const float world[3],
                                float *sx, float *sy) {
  float clip[4];

  scene3dMatTransform(clip, cam->viewProj, world[0], world[1], world[2], 1.0f);
  if (clip[3] <= 1e-5f) return false;
  if (sx != NULL) *sx = (clip[0] / clip[3] * 0.5f + 0.5f) * cam->viewW;
  if (sy != NULL) *sy = (0.5f - clip[1] / clip[3] * 0.5f) * cam->viewH;
  return true;
}

float scene3dAnimTrack(float links, float blur) {
  float part = links - floorf(links);
  int level = (int)(blur * 8.0f + 0.5f);
  if (level < 0) level = 0;
  if (level > 8) level = 8;
  /* The shader halves the number: the whole part is the blur, the rest the
     place within one link. */
  if (part > 0.999f) part = 0.999f;
  return (float)(2 * level) + part;
}

void scene3dTrackShift(const float advance[2], double links, float shift[2]) {
  double squares = links / SCENE3D_TRACK_LINKS_PER_SQUARE;
  int k;
  for (k = 0; k < 2; k++) {
    double at = (double)advance[k] * squares;
    double part = at - floor(at);
    /* A part a rounding below 1 is a whole repeat: no shift at all. */
    shift[k] = (float)part;
    if (!(shift[k] >= 0.0f && shift[k] < 1.0f)) shift[k] = 0.0f;
  }
}

void scene3dMatSetAnim(float m[16], const float anim[SCENE3D_ANIM_COUNT]) {
  m[3] = anim[0];
  m[7] = anim[1];
  m[11] = anim[2];
  m[15] = 1.0f + anim[3];
}

void scene3dMatTakeAnim(float m[16], float anim[SCENE3D_ANIM_COUNT]) {
  anim[0] = m[3];
  anim[1] = m[7];
  anim[2] = m[11];
  anim[3] = m[15] - 1.0f;
  m[3] = m[7] = m[11] = 0.0f;
  m[15] = 1.0f;
}
