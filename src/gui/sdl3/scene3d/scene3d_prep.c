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
 *Name:          Scene3D Preparation
 *Filename:      scene3d_prep.c
 *Purpose:
 *  The 3D view's first preparation as numbers. See
 *  scene3d_prep.h.
 *********************************************************/

#include "scene3d_prep.h"

#include <stdlib.h>
#include <string.h>

/* PIPELINES, MODELS, IMAGES, GROUND: each step's share of the time, from
   cold first switches measured on lavapipe (pipelines 14.3 s, models about
   140 ms, images about 20 ms, ground about 250 ms) and the 4 s the
   pipelines took on a Windows GPU with nothing cached, where the other
   steps take about what they take here. */
static const float kWeight[SCENE3D_PREP_STEPS] = {0.88f, 0.05f, 0.01f, 0.06f};

float scene3dPrepWeight(int step) {
  if (step < SCENE3D_PREP_FIRST ||
      step >= SCENE3D_PREP_FIRST + SCENE3D_PREP_STEPS) {
    return 0.0f;
  }
  return kWeight[step - SCENE3D_PREP_FIRST];
}

bool scene3dPrepWorthShowing(bool pipelinesHeld, bool modelsHeld) {
  return !pipelinesHeld || !modelsHeld;
}

int scene3dPrepPresentation(bool pipelinesHeld, bool modelsHeld,
                            bool pressed) {
  if (!scene3dPrepWorthShowing(pipelinesHeld, modelsHeld)) {
    return SCENE3D_PREP_SHOW_NONE;
  }
  return pressed ? SCENE3D_PREP_SHOW_BAR : SCENE3D_PREP_SHOW_SCREEN;
}

static bool prepNeeded(const Scene3dPrep *p, int step) {
  return step >= SCENE3D_PREP_FIRST &&
         step < SCENE3D_PREP_FIRST + SCENE3D_PREP_STEPS &&
         p->needed[step - SCENE3D_PREP_FIRST];
}

/* The first step from `from` on with work, or DONE. */
static int prepFrom(const Scene3dPrep *p, int from) {
  int step;
  for (step = from; step < SCENE3D_PREP_DONE; step++) {
    if (prepNeeded(p, step)) {
      return step;
    }
  }
  return SCENE3D_PREP_DONE;
}

void scene3dPrepStart(Scene3dPrep *p, int show, bool pipelines, bool models) {
  if (p == NULL || scene3dPrepRunning(p)) {
    return;
  }
  memset(p, 0, sizeof *p);
  p->show = show == SCENE3D_PREP_SHOW_BAR ? SCENE3D_PREP_SHOW_BAR
                                          : SCENE3D_PREP_SHOW_SCREEN;
  p->wanted = true;
  p->needed[SCENE3D_PREP_PIPELINES - SCENE3D_PREP_FIRST] = pipelines;
  p->needed[SCENE3D_PREP_MODELS - SCENE3D_PREP_FIRST] = models;
  p->needed[SCENE3D_PREP_IMAGES - SCENE3D_PREP_FIRST] = true;
  /* Under the bar the picture stays 2D until the view is ready, so no view
     draws a first ground to wait for. */
  p->needed[SCENE3D_PREP_GROUND - SCENE3D_PREP_FIRST] =
      p->show == SCENE3D_PREP_SHOW_SCREEN;
  p->step = prepFrom(p, SCENE3D_PREP_FIRST);
}

bool scene3dPrepRunning(const Scene3dPrep *p) {
  return p != NULL && p->step >= SCENE3D_PREP_FIRST &&
         p->step < SCENE3D_PREP_DONE;
}

void scene3dPrepSetWanted(Scene3dPrep *p, bool wanted) {
  if (scene3dPrepRunning(p)) {
    p->wanted = wanted;
  }
}

int scene3dPrepShowNow(const Scene3dPrep *p) {
  if (!scene3dPrepRunning(p)) {
    return SCENE3D_PREP_SHOW_NONE;
  }
  if (p->show == SCENE3D_PREP_SHOW_SCREEN) {
    return SCENE3D_PREP_SHOW_SCREEN;
  }
  return p->wanted ? SCENE3D_PREP_SHOW_BAR : SCENE3D_PREP_SHOW_NONE;
}

bool scene3dPrepMayWork(const Scene3dPrep *p) {
  return scene3dPrepRunning(p) &&
         (p->show != SCENE3D_PREP_SHOW_SCREEN || p->framesShown > 0);
}

void scene3dPrepShown(Scene3dPrep *p) {
  if (scene3dPrepRunning(p) && p->framesShown < 0x7fffffff) {
    p->framesShown++;
  }
}

void scene3dPrepSetWithin(Scene3dPrep *p, float within) {
  if (!scene3dPrepRunning(p)) {
    return;
  }
  if (!(within > 0.0f)) within = 0.0f;
  if (within > 1.0f) within = 1.0f;
  if (within > p->within) {
    p->within = within;
  }
}

void scene3dPrepNext(Scene3dPrep *p) {
  if (!scene3dPrepRunning(p)) {
    return;
  }
  p->step = prepFrom(p, p->step + 1);
  p->within = 0.0f;
}

void scene3dPrepFail(Scene3dPrep *p) {
  if (!scene3dPrepRunning(p)) {
    return;
  }
  p->step = SCENE3D_PREP_DONE;
  p->within = 0.0f;
  p->failed = true;
}

void scene3dPrepCancel(Scene3dPrep *p) {
  if (p != NULL) {
    memset(p, 0, sizeof *p);
  }
}

float scene3dPrepProgress(const Scene3dPrep *p) {
  float total = 0.0f, done = 0.0f;
  int step;
  if (p == NULL || p->step == SCENE3D_PREP_IDLE) {
    return 0.0f;
  }
  if (p->step >= SCENE3D_PREP_DONE) {
    return 1.0f;
  }
  for (step = SCENE3D_PREP_FIRST; step < SCENE3D_PREP_DONE; step++) {
    if (!prepNeeded(p, step)) {
      continue;
    }
    total += scene3dPrepWeight(step);
    if (step < p->step) {
      done += scene3dPrepWeight(step);
    } else if (step == p->step) {
      done += scene3dPrepWeight(step) * p->within;
    }
  }
  if (!(total > 0.0f)) {
    return 0.0f;
  }
  done /= total;
  return done > 1.0f ? 1.0f : done;
}

void scene3dPrepGroundFrame(Scene3dPrep *p, int built, int waiting) {
  if (!scene3dPrepRunning(p) || p->step != SCENE3D_PREP_GROUND) {
    return;
  }
  if (built < 0) built = 0;
  if (waiting < 0) waiting = 0;
  p->groundSeen = true;
  if (built + waiting > 0) {
    scene3dPrepSetWithin(p, (float)built / (float)(built + waiting));
  }
  if (waiting == 0 && built > 0) {
    scene3dPrepNext(p);
  } else if (waiting == 0 &&
             ++p->groundEmpty >= SCENE3D_PREP_GROUND_EMPTY_FRAMES) {
    scene3dPrepNext(p);
  } else if (waiting > 0) {
    p->groundEmpty = 0;
  }
}

void scene3dPrepGroundTick(Scene3dPrep *p, uint64_t nowMs) {
  if (!scene3dPrepRunning(p) || p->step != SCENE3D_PREP_GROUND) {
    return;
  }
  if (p->groundSinceMs == 0) {
    /* The first tick of the step; 0 is never a time it is given at. */
    p->groundSinceMs = nowMs > 0 ? nowMs : 1;
  }
  if (p->groundSeen) {
    p->groundSeen = false;
    p->groundQuiet = 0;
  } else if (++p->groundQuiet >= SCENE3D_PREP_GROUND_QUIET_FRAMES) {
    scene3dPrepNext(p);
    return;
  }
  if (nowMs >= p->groundSinceMs &&
      nowMs - p->groundSinceMs >= SCENE3D_PREP_GROUND_MAX_MS) {
    scene3dPrepNext(p);
  }
}

uint32_t scene3dPrepSlowParse(const char *text) {
  char *end = NULL;
  long ms;
  if (text == NULL || text[0] == '\0') {
    return 0u;
  }
  ms = strtol(text, &end, 10);
  if (end == text || ms <= 0) {
    return 0u;
  }
  if ((unsigned long)ms > SCENE3D_PREP_SLOW_MAX_MS) {
    return SCENE3D_PREP_SLOW_MAX_MS;
  }
  return (uint32_t)ms;
}

float scene3dPrepSlowWithin(float within, uint64_t sinceMs, uint32_t slowMs) {
  float allowed;
  if (slowMs == 0u) {
    return within;
  }
  allowed = sinceMs >= slowMs ? 1.0f : (float)sinceMs / (float)slowMs;
  return within < allowed ? within : allowed;
}

bool scene3dPrepSlowDone(uint64_t sinceMs, uint32_t slowMs) {
  return slowMs == 0u || sinceMs >= slowMs;
}
