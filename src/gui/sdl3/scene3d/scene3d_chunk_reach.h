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
 *Name:          Scene3D chunk reach
 *Filename:      scene3d_chunk_reach.h
 *Purpose:
 *  Where a chunk of ground stands to the camera, which
 *  decides whether it is drawn and where a chunk with
 *  nothing built yet is built. A chunk is drawn when its
 *  middle is within the draw's reach of what the camera
 *  looks at and not behind the eye by more than its own
 *  size. Of those, the few the ground under what the camera
 *  looks at lies in are built on the frame's own thread
 *  when they have nothing built, so the picture is never
 *  empty there; the rest are built on the ground builder's
 *  threads and missing for the frames that takes. So are
 *  the chunks one chunk past the draw's reach, and those
 *  behind the eye within it, while the threads have room,
 *  so that the ground the camera comes to next is there
 *  before it is drawn.
 *
 *  Header only, so the view and the unit tests use the same
 *  sum.
 *********************************************************/

#ifndef SCENE3D_CHUNK_REACH_H
#define SCENE3D_CHUNK_REACH_H

typedef enum Scene3dChunkReach {
  /* Further than the ring past the draw's reach: nothing is built for it. */
  SCENE3D_CHUNK_OUT = 0,
  /* Not drawn, but within a chunk of being drawn: built on the builder's
     threads when they have room after the drawn chunks. */
  SCENE3D_CHUNK_AHEAD,
  /* Drawn: built on the builder's threads. */
  SCENE3D_CHUNK_SHOWN,
  /* Drawn, under what the camera looks at: built here and now. */
  SCENE3D_CHUNK_HERE
} Scene3dChunkReach;

/* The camera as the sum takes it, in squares; y is up. */
typedef struct Scene3dChunkReachCamera {
  float target[3];  /* what the camera looks at */
  float eye[3];
  float forward[3]; /* from the eye towards the target, of length 1 */
  float drawReach;  /* how far from the target a drawn chunk's middle is */
  float behind;     /* how far behind the eye a drawn chunk's middle is */
  float ring;       /* how far past drawReach chunks are built ahead */
  float hereReach;  /* how near the target a chunk built here comes */
} Scene3dChunkReachCamera;

/* Where the chunk whose middle is at (middleX, middleZ) and whose sides are
 * side squares long stands to the camera. */
static inline Scene3dChunkReach scene3dChunkReachOf(
    const Scene3dChunkReachCamera *cam, float middleX, float middleZ,
    float side) {
  float dx = middleX - cam->target[0], dz = middleZ - cam->target[2];
  float dist2 = dx * dx + dz * dz;
  float along = (middleX - cam->eye[0]) * cam->forward[0] +
                (0.0f - cam->eye[1]) * cam->forward[1] +
                (middleZ - cam->eye[2]) * cam->forward[2];
  float outer = cam->drawReach + cam->ring;
  if (dist2 > cam->drawReach * cam->drawReach || along < -cam->behind) {
    return dist2 <= outer * outer ? SCENE3D_CHUNK_AHEAD : SCENE3D_CHUNK_OUT;
  }
  /* How far the target is outside the chunk's square, along each side. */
  float half = 0.5f * side;
  float outX = (dx < 0.0f ? -dx : dx) - half;
  float outZ = (dz < 0.0f ? -dz : dz) - half;
  if (outX < 0.0f) outX = 0.0f;
  if (outZ < 0.0f) outZ = 0.0f;
  if (outX * outX + outZ * outZ <= cam->hereReach * cam->hereReach) {
    return SCENE3D_CHUNK_HERE;
  }
  return SCENE3D_CHUNK_SHOWN;
}

#endif /* SCENE3D_CHUNK_REACH_H */
