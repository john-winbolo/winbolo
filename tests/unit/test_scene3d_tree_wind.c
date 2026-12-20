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
 *Name:          Scene3D tree wind tests
 *Filename:      test_scene3d_tree_wind.c
 *Purpose:
 *  The wind on a tree's crown (scene3d_tree_wind.c, as the
 *  vertex shader has it): a tree stands still most of the
 *  time and moves, far enough to be seen, as a gust passes
 *  every so often; it never moves further than the sway
 *  allows, and leans downwind more than up it; neighbouring
 *  trees are in the same gust but do not sway in step; and
 *  nothing jumps where the shader's clock wraps.
 *********************************************************/

#include <math.h>
#include <stdbool.h>

#include "test_harness.h"
#include "scene3d/scene3d_tree_wind.h"

/* The vertex shader's clock wraps at 200 pi seconds (SCENE3D_SWAY_PERIOD in
 * scene3d_gpu.c). */
#define TREE_WIND_PERIOD 628.3185307179586

/* Feet of trees about a map, some on whole squares and some between. */
static const float kFeet[][2] = {
    { 33.5f, 43.5f }, { 34.1f, 43.6f }, { 120.25f, 7.75f },
    { 3.4f, 250.2f }, { 77.0f, 77.0f }, { 200.6f, 140.3f },
};
#define FEET (int)(sizeof kFeet / sizeof kFeet[0])

/* The most the crown's top moves from where it is at `from` over the next
 * `seconds`, sampled every 50 ms. */
static float movedOver(float footX, float footZ, float from, float seconds) {
  float first[2], at[2], most = 0.0f;
  scene3dTreeWind(from, footX, footZ, true, first);
  for (float s = 0.05f; s <= seconds + 1e-4f; s += 0.05f) {
    scene3dTreeWind(from + s, footX, footZ, true, at);
    float d = hypotf(at[0] - first[0], at[1] - first[1]);
    if (d > most) most = d;
  }
  return most;
}

int run_scene3d_tree_wind_moves(void) {
  /* Watched for forty seconds from any moment, every tree is caught by a
     gust and its crown's top moves a good part of the sway. */
  float least = 1e9f;
  for (int f = 0; f < FEET; f++) {
    for (float t = 0.0f; t < 300.0f; t += 1.3f) {
      float m = movedOver(kFeet[f][0], kFeet[f][1], t, 40.0f);
      if (m < least) least = m;
    }
  }
  UT_ASSERT_MSG(least >= 0.25f * SCENE3D_TREE_SWAY,
                "least movement over 40 s %.4f squares", least);
  return 0;
}

int run_scene3d_tree_wind_rests(void) {
  /* A tree is at rest when its crown's top moves less than a hundredth of
     the sway over the next half second. It rests most of the time, and is
     moving between a fifth and two fifths of it, in a handful of gusts a
     minute, each a few seconds long. */
  for (int f = 0; f < FEET; f++) {
    int still = 0, samples = 0, gusts = 0;
    bool wasStill = true;
    for (float t = 0.0f; t < 300.0f; t += 0.25f) {
      bool isStill = movedOver(kFeet[f][0], kFeet[f][1], t, 0.5f) <
                     0.01f * SCENE3D_TREE_SWAY;
      if (isStill) still++;
      if (wasStill && !isStill) gusts++;
      wasStill = isStill;
      samples++;
    }
    float resting = (float)still / (float)samples;
    UT_ASSERT_MSG(resting >= 0.6f && resting <= 0.8f,
                  "tree at (%.2f, %.2f) at rest %.2f of the time",
                  kFeet[f][0], kFeet[f][1], resting);
    /* 300 s is five minutes: two to six gusts a minute. */
    UT_ASSERT_MSG(gusts >= 10 && gusts <= 30,
                  "tree at (%.2f, %.2f) caught by %d gusts in 5 minutes",
                  kFeet[f][0], kFeet[f][1], gusts);
  }
  return 0;
}

int run_scene3d_tree_wind_limits(void) {
  float most = 0.0f, downwind = 0.0f;
  int samples = 0;
  for (int f = 0; f < FEET; f++) {
    for (float t = 0.0f; t < 120.0f; t += 0.05f) {
      float at[2];
      scene3dTreeWind(t, kFeet[f][0], kFeet[f][1], true, at);
      float d = hypotf(at[0], at[1]);
      if (d > most) most = d;
      /* Downwind is west and a little north. */
      downwind += -0.95f * at[0] - 0.32f * at[1];
      samples++;
    }
  }
  UT_ASSERT_MSG(most <= SCENE3D_TREE_SWAY,
                "crown top moved %.4f squares, over the sway", most);
  UT_ASSERT_MSG(downwind / (float)samples > 0.1f * SCENE3D_TREE_SWAY,
                "mean lean downwind %.4f squares",
                downwind / (float)samples);
  return 0;
}

int run_scene3d_tree_wind_neighbours(void) {
  /* Two trees a third of a square apart, as in a forest, and leaves that do
     not say where their foot is, a third of a square from each other: the
     two trees move apart, and the leaves together. */
  float apart = 0.0f, same = 0.0f;
  for (float t = 0.0f; t < 120.0f; t += 0.05f) {
    float a[2], b[2], c[2], d[2];
    scene3dTreeWind(t, 40.5f, 40.5f, true, a);
    scene3dTreeWind(t, 40.83f, 40.5f, true, b);
    scene3dTreeWind(t, 40.5f, 40.5f, false, c);
    scene3dTreeWind(t, 40.5f, 40.83f, false, d);
    float ab = hypotf(a[0] - b[0], a[1] - b[1]);
    float cd = hypotf(c[0] - d[0], c[1] - d[1]);
    if (ab > apart) apart = ab;
    if (cd > same) same = cd;
  }
  UT_ASSERT_MSG(apart >= 0.3f * SCENE3D_TREE_SWAY,
                "neighbouring trees at most %.4f squares apart: in step",
                apart);
  UT_ASSERT_MSG(same <= 0.1f * SCENE3D_TREE_SWAY,
                "leaves with no foot %.4f squares apart", same);
  /* A gust is a band that runs downwind: trees a square apart are in it
     nearly together, while trees thirty squares apart are often in
     different weather. */
  float near = 0.0f, far = 0.0f;
  for (float t = 0.0f; t < 300.0f; t += 0.1f) {
    float g = scene3dWindGust(t, 40.5f, 40.5f);
    near += fabsf(g - scene3dWindGust(t, 41.5f, 40.5f));
    far += fabsf(g - scene3dWindGust(t, 70.5f, 40.5f));
  }
  UT_ASSERT_MSG(near < 0.25f * far,
                "gusts a square apart differ by %.3f, thirty apart by %.3f",
                near, far);
  return 0;
}

int run_scene3d_tree_wind_wrap(void) {
  for (int f = 0; f < FEET; f++) {
    for (float t = 0.0f; t < 5.0f; t += 0.5f) {
      float a[2], b[2];
      scene3dTreeWind(t, kFeet[f][0], kFeet[f][1], true, a);
      scene3dTreeWind((float)(t + TREE_WIND_PERIOD), kFeet[f][0],
                      kFeet[f][1], true, b);
      /* A float of 628 holds a 16000th of a second: the two times are as
         near the same as that allows. */
      UT_ASSERT_MSG(hypotf(a[0] - b[0], a[1] - b[1]) <=
                        0.02f * SCENE3D_TREE_SWAY,
                    "wind jumps at the clock's wrap: (%.4f, %.4f) and "
                    "(%.4f, %.4f) at t %.2f",
                    a[0], a[1], b[0], b[1], t);
    }
  }
  return 0;
}
