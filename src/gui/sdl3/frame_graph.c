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
 *Name:          Frame Time Graph
 *Filename:      frame_graph.c
 *Purpose:
 *  See frame_graph.h.
 *********************************************************/

#include "frame_graph.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../common/prefs.h"

/* The most frames the slowest 1% of a full ring is. */
#define FRAME_GRAPH_LOW_MAX ((FRAME_GRAPH_FRAMES + 99) / 100)

static FrameGraph s_game;
static bool       s_shown = false;

void frameGraphClear(FrameGraph *g) {
  if (g == NULL) {
    return;
  }
  memset(g, 0, sizeof *g);
}

void frameGraphAdd(FrameGraph *g, float frameMs, float waitMs) {
  if (g == NULL) {
    return;
  }
  if (!(frameMs > 0.0f)) frameMs = 0.0f;
  if (!(waitMs > 0.0f)) waitMs = 0.0f;
  if (waitMs > frameMs) waitMs = frameMs;
  if (g->next < 0 || g->next >= FRAME_GRAPH_FRAMES) g->next = 0;
  g->frameMs[g->next] = frameMs;
  g->waitMs[g->next] = waitMs;
  g->next = (g->next + 1) % FRAME_GRAPH_FRAMES;
  if (g->count < FRAME_GRAPH_FRAMES) g->count++;
}

int frameGraphCount(const FrameGraph *g) {
  return g != NULL ? g->count : 0;
}

/* Where frame i of those kept is in the ring. */
static int slotOf(const FrameGraph *g, int i) {
  int first = g->next - g->count;
  if (first < 0) first += FRAME_GRAPH_FRAMES;
  return (first + i) % FRAME_GRAPH_FRAMES;
}

bool frameGraphAt(const FrameGraph *g, int i, float *frameMs, float *waitMs) {
  if (g == NULL || i < 0 || i >= g->count) {
    return false;
  }
  int slot = slotOf(g, i);
  if (frameMs != NULL) *frameMs = g->frameMs[slot];
  if (waitMs != NULL) *waitMs = g->waitMs[slot];
  return true;
}

bool frameGraphStatsOf(const FrameGraph *g, FrameGraphStats *out) {
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof *out);
  if (g == NULL || g->count <= 0) {
    return false;
  }
  /* The slowest few, slowest first, found in the one pass. */
  float slow[FRAME_GRAPH_LOW_MAX];
  int want = (g->count + 99) / 100;
  int have = 0;
  double total = 0.0, wait = 0.0;
  for (int i = 0; i < g->count; i++) {
    int slot = slotOf(g, i);
    float ms = g->frameMs[slot];
    total += ms;
    wait += g->waitMs[slot];
    int at = have;
    while (at > 0 && slow[at - 1] < ms) at--;
    if (at < want) {
      int last = have < want ? have : want - 1;
      for (int j = last; j > at; j--) slow[j] = slow[j - 1];
      slow[at] = ms;
      if (have < want) have++;
    }
  }
  double slowTotal = 0.0;
  for (int i = 0; i < have; i++) slowTotal += slow[i];
  out->frames = g->count;
  out->lastMs = g->frameMs[slotOf(g, g->count - 1)];
  out->avgMs = (float)(total / (double)g->count);
  out->worstMs = slow[0];
  out->lowFps = slowTotal > 0.0 ? (float)(1000.0 * (double)have / slowTotal)
                                : 0.0f;
  out->avgFps = total > 0.0 ? (float)(1000.0 * (double)g->count / total)
                            : 0.0f;
  out->waitShare = total > 0.0 ? (float)(wait / total) : 0.0f;
  return true;
}

float frameGraphScaleMs(float worstMs, float refreshMs) {
  static const float kSteps[] = { 20.0f,  33.4f,  50.0f,  66.7f,
                                  100.0f, 200.0f, 500.0f, 1000.0f };
  float least = refreshMs > 0.0f ? refreshMs * 2.0f : 0.0f;
  for (size_t i = 0; i < sizeof kSteps / sizeof kSteps[0]; i++) {
    if (worstMs <= kSteps[i] && least <= kSteps[i] + 0.05f) {
      return kSteps[i];
    }
  }
  return 2000.0f;
}

float frameGraphSpark(const float *frameMs, int count, float *out, int n) {
  float worst = 0.0f;
  if (out == NULL || n <= 0) {
    return 0.0f;
  }
  for (int i = 0; i < n; i++) out[i] = 0.0f;
  if (frameMs == NULL || count <= 0) {
    return 0.0f;
  }
  if (count < n) {
    /* Fewer frames than bars: each frame fills the bars of its share. */
    for (int i = 0; i < n; i++) {
      float ms = frameMs[(int)((long long)i * count / n)];
      if (ms < 0.0f) ms = 0.0f;
      out[i] = ms;
      if (ms > worst) worst = ms;
    }
    return worst;
  }
  for (int f = 0; f < count; f++) {
    int bar = (int)((long long)f * n / count);
    float ms = frameMs[f] > 0.0f ? frameMs[f] : 0.0f;
    if (ms > out[bar]) out[bar] = ms;
    if (ms > worst) worst = ms;
  }
  return worst;
}

FrameGraph *frameGraphGame(void) {
  return &s_game;
}

bool frameGraphShown(void) {
  return s_shown;
}

void frameGraphSetShown(bool shown) {
  s_shown = shown;
}

/* One past the last scancode SDL names (SDL_SCANCODE_COUNT). */
#define FRAME_GRAPH_SCANCODES 512

int frameGraphKeyRead(void) {
  char def[16], buff[32];
  snprintf(def, sizeof def, "%d", FRAME_GRAPH_KEY_DEFAULT);
  prefsGetString("KEYS", "Frame Graph", def, buff, sizeof buff);
  char *end = NULL;
  long code = strtol(buff, &end, 10);
  if (end == buff || *end != '\0' || code < 0 ||
      code >= FRAME_GRAPH_SCANCODES) {
    return FRAME_GRAPH_KEY_DEFAULT;
  }
  return (int)code;
}

void frameGraphKeyWrite(int scancode) {
  char buff[16];
  if (scancode < 0 || scancode >= FRAME_GRAPH_SCANCODES) scancode = 0;
  snprintf(buff, sizeof buff, "%d", scancode);
  prefsSetString("KEYS", "Frame Graph", buff);
}
