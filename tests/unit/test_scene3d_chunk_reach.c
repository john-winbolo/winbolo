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
 *Name:          Test - Scene3D chunk reach
 *Filename:      test_scene3d_chunk_reach.c
 *Purpose:
 * Which chunks of ground the 3D view draws, which of those
 * with nothing built yet it builds on the frame's own thread
 * and which on the ground builder's threads, and which it
 * builds ahead of being drawn (scene3d_chunk_reach.h).
 *********************************************************/

#include "test_harness.h"
#include "scene3d/scene3d_chunk_reach.h"

/* A chunk's side in squares, as the view's. */
#define SIDE 16.0f

/* The middle of chunk (cx, cy). */
static Scene3dChunkReach reachOf(const Scene3dChunkReachCamera *cam, int cx,
                                 int cy) {
  return scene3dChunkReachOf(cam, ((float)cx + 0.5f) * SIDE,
                             ((float)cy + 0.5f) * SIDE, SIDE);
}

int run_scene3d_chunk_reach(void) {
  /* Looking along +z at (100, 0, 100) from 10 squares back and 8 up, with
     the view's own numbers: drawn to 57.4 squares from the target, a chunk's
     middle up to 11.4 behind the eye, one chunk more ahead, built here
     within 6 squares of the target. */
  Scene3dChunkReachCamera cam;
  cam.target[0] = 100.0f;
  cam.target[1] = 0.0f;
  cam.target[2] = 100.0f;
  cam.eye[0] = 100.0f;
  cam.eye[1] = 8.0f;
  cam.eye[2] = 90.0f;
  cam.forward[0] = 0.0f;
  cam.forward[1] = -0.6246950f;
  cam.forward[2] = 0.7808688f;
  cam.drawReach = 57.4f;
  cam.behind = 11.4f;
  cam.ring = SIDE;
  cam.hereReach = 6.0f;

  /* The chunk the target is in, (6, 6) from 96 to 112, is built here. */
  UT_ASSERT(reachOf(&cam, 6, 6) == SCENE3D_CHUNK_HERE);
  /* The target is 4 squares from the chunk to its west (80 to 96): within
     6, so it is built here too; the one to its east (112 to 128) is 12 off
     and goes to the threads. */
  UT_ASSERT(reachOf(&cam, 5, 6) == SCENE3D_CHUNK_HERE);
  UT_ASSERT(reachOf(&cam, 7, 6) == SCENE3D_CHUNK_SHOWN);
  /* So does every other drawn chunk: two chunks ahead, middle 36 off. */
  UT_ASSERT(reachOf(&cam, 6, 8) == SCENE3D_CHUNK_SHOWN);
  /* Nearer the target than hereReach only diagonally counts as near: the
     chunk to the north-west (80 to 96 both ways) is 4 squares off each way,
     5.7 in all. */
  UT_ASSERT(reachOf(&cam, 5, 5) == SCENE3D_CHUNK_HERE);

  /* Three chunks ahead, middle 52 off: still drawn. Four ahead, middle 68
     off, past 57.4 but within a chunk more: built ahead. Five ahead, 84
     off: nothing. */
  UT_ASSERT(reachOf(&cam, 6, 9) == SCENE3D_CHUNK_SHOWN);
  UT_ASSERT(reachOf(&cam, 6, 10) == SCENE3D_CHUNK_AHEAD);
  UT_ASSERT(reachOf(&cam, 6, 11) == SCENE3D_CHUNK_OUT);

  /* Behind the eye: (6, 3) has its middle at z 56, 34 squares behind the
     eye along the ground and 21.5 along the line of sight, which looks
     down, more than the 11.4 a drawn chunk may be. Not drawn, but within
     reach of the target, so built ahead. (6, 4), middle at z 72, is 18
     behind along the ground but only 9.1 along the line of sight: drawn. */
  UT_ASSERT(reachOf(&cam, 6, 3) == SCENE3D_CHUNK_AHEAD);
  UT_ASSERT(reachOf(&cam, 6, 4) == SCENE3D_CHUNK_SHOWN);
  /* (6, 5), middle at z 88, is 2 behind the eye: drawn, and 4 from the
     target, so built here. */
  UT_ASSERT(reachOf(&cam, 6, 5) == SCENE3D_CHUNK_HERE);

  /* A target in a corner of a chunk brings its three neighbours there in
     too, and no more. */
  cam.target[0] = 111.0f;
  cam.target[2] = 111.0f;
  cam.eye[0] = 111.0f;
  cam.eye[2] = 101.0f;
  UT_ASSERT(reachOf(&cam, 6, 6) == SCENE3D_CHUNK_HERE);
  UT_ASSERT(reachOf(&cam, 7, 6) == SCENE3D_CHUNK_HERE);
  UT_ASSERT(reachOf(&cam, 6, 7) == SCENE3D_CHUNK_HERE);
  UT_ASSERT(reachOf(&cam, 7, 7) == SCENE3D_CHUNK_HERE);
  UT_ASSERT(reachOf(&cam, 5, 6) == SCENE3D_CHUNK_SHOWN);
  UT_ASSERT(reachOf(&cam, 8, 7) == SCENE3D_CHUNK_SHOWN);

  /* Straight down over the target, nothing is behind the eye: every chunk
     in reach is drawn, on all sides. */
  cam.eye[0] = 111.0f;
  cam.eye[1] = 40.0f;
  cam.eye[2] = 111.0f;
  cam.forward[0] = 0.0f;
  cam.forward[1] = -1.0f;
  cam.forward[2] = 0.0f;
  UT_ASSERT(reachOf(&cam, 6, 4) == SCENE3D_CHUNK_SHOWN);
  UT_ASSERT(reachOf(&cam, 4, 6) == SCENE3D_CHUNK_SHOWN);
  UT_ASSERT(reachOf(&cam, 6, 2) == SCENE3D_CHUNK_AHEAD);
  UT_ASSERT(reachOf(&cam, 6, 1) == SCENE3D_CHUNK_OUT);

  return 0;
}
