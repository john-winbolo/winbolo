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
 *Name:          Automatic 3D Quality
 *Filename:      auto_quality.c
 *Purpose:
 *  See auto_quality.h.
 *********************************************************/

#include "auto_quality.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../common/prefs.h"
#include "../../client_frontend/frame_pacing.h"  /* FRAME_LIMIT_* */

#define AUTO_QUALITY_SECTION "WINDOW"
#define AUTO_QUALITY_KEY     "3D View Check"

int autoQualityWantedFps(int refreshHz) {
  if (refreshHz <= 0 || refreshHz > AUTO_QUALITY_RATE_MAX) {
    return AUTO_QUALITY_RATE_MAX;
  }
  return refreshHz;
}

int autoQualityWantedFpsFor(int refreshHz, int frameLimit) {
  int chosen;
  if (frameLimit == FRAME_LIMIT_60) {
    chosen = 60;
  } else if (frameLimit == FRAME_LIMIT_30) {
    chosen = 30;
  } else {
    return autoQualityWantedFps(refreshHz);
  }
  return refreshHz > 0 && refreshHz < chosen ? refreshHz : chosen;
}

bool autoQualityPaced(const AutoQualityReading *r, int refreshHz) {
  if (r == NULL || !r->ok) {
    return false;
  }
  if (r->vsyncOn) {
    return true;
  }
  if (refreshHz <= 0 || r->medianMs <= 0.0f) {
    return false;
  }
  float interval = 1000.0f / (float)refreshHz;
  return fabsf(r->medianMs - interval) <= interval * AUTO_QUALITY_PACED_NEAR &&
         r->waitMs >= r->medianMs * AUTO_QUALITY_PACED_WAIT;
}

bool autoQualityHolds(const AutoQualityReading *r, int wantedFps,
                      int refreshHz) {
  if (r == NULL || !r->ok || r->frames < AUTO_QUALITY_MIN_FRAMES ||
      wantedFps <= 0 || r->slowMs <= 0.0f) {
    return false;
  }
  if (autoQualityPaced(r, refreshHz) && refreshHz > 0) {
    /* The spare cannot be seen behind the display's pacing: it holds when
       the frames kept the display's interval, on a display at least as
       fast as the wanted rate. */
    float interval = 1000.0f / (float)refreshHz;
    return refreshHz >= wantedFps &&
           r->slowMs <= interval * AUTO_QUALITY_PACED_SLACK;
  }
  float budget = 1000.0f / ((float)wantedFps * AUTO_QUALITY_SPARE);
  return r->slowMs <= budget;
}

void autoQualityBegin(AutoQualityCheck *c, int refreshHz) {
  if (c == NULL) {
    return;
  }
  memset(c, 0, sizeof *c);
  c->refreshHz = refreshHz > 0 ? refreshHz : 0;
  c->wantedFps = autoQualityWantedFps(refreshHz);
}

int autoQualityNext(const AutoQualityCheck *c) {
  if (c == NULL) {
    return -1;
  }
  if (!c->measured[AUTO_QUALITY_HIGH]) {
    return AUTO_QUALITY_HIGH;
  }
  if (c->holds[AUTO_QUALITY_HIGH]) {
    return c->measured[AUTO_QUALITY_ULTRA] ? -1 : AUTO_QUALITY_ULTRA;
  }
  if (!c->measured[AUTO_QUALITY_MEDIUM]) {
    return AUTO_QUALITY_MEDIUM;
  }
  if (c->holds[AUTO_QUALITY_MEDIUM]) {
    return -1;
  }
  return c->measured[AUTO_QUALITY_LOW] ? -1 : AUTO_QUALITY_LOW;
}

int autoQualityRunsMost(const AutoQualityCheck *c) {
  AutoQualityCheck rest;
  int most;
  if (c == NULL) {
    return 0;
  }
  /* The runs still to come if each fails, which is the longest way on: a
     level that holds sends the check up one level or ends it. */
  rest = *c;
  most = c->runs;
  for (int guard = 0; guard < AUTO_QUALITY_LEVELS; guard++) {
    int level = autoQualityNext(&rest);
    if (level < 0) {
      break;
    }
    rest.measured[level] = true;
    rest.holds[level] = false;
    most++;
  }
  return most;
}

void autoQualityGive(AutoQualityCheck *c, int level,
                     const AutoQualityReading *r) {
  if (c == NULL || r == NULL || level < 0 || level >= AUTO_QUALITY_LEVELS) {
    return;
  }
  if (!c->measured[level]) {
    c->runs++;
  }
  c->measured[level] = true;
  c->reading[level] = *r;
  c->paced[level] = autoQualityPaced(r, c->refreshHz);
  c->holds[level] = autoQualityHolds(r, c->wantedFps, c->refreshHz);
}

int autoQualityRoundFps(float fps) {
  int whole;
  if (!(fps >= 1.0f)) {
    return 1;
  }
  if (fps > 100000.0f) {
    fps = 100000.0f;
  }
  if (fps < 30.0f) {
    return (int)(fps + 0.5f);
  }
  whole = (int)(fps / 5.0f + 0.5f) * 5;
  return whole;
}

void autoQualityOutcomeOf(const AutoQualityCheck *c, AutoQualityOutcome *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof *out);
  if (c == NULL) {
    return;
  }
  out->wantedFps = c->wantedFps;
  /* The highest level that holds. */
  int level = -1;
  for (int i = AUTO_QUALITY_LEVELS - 1; i >= 0; i--) {
    if (c->measured[i] && c->holds[i]) {
      level = i;
      break;
    }
  }
  if (level >= 0) {
    out->holds = true;
  } else if (c->measured[AUTO_QUALITY_LOW] && c->reading[AUTO_QUALITY_LOW].ok) {
    /* Nothing holds: the lowest, and the caller says so. */
    level = AUTO_QUALITY_LOW;
  } else {
    /* No figures from the lowest level measured: when a higher one was
       drawn and did not hold, the lowest is still the choice; when nothing
       was drawn at all there is nothing to choose from. */
    bool anyDrawn = false;
    for (int i = 0; i < AUTO_QUALITY_LEVELS; i++) {
      if (c->measured[i] && c->reading[i].ok) anyDrawn = true;
    }
    if (!anyDrawn) {
      return;
    }
    level = AUTO_QUALITY_LOW;
  }
  out->ok = true;
  out->level = level;
  out->paced = c->paced[level];
  if (c->measured[level] && c->reading[level].ok) {
    if (out->paced && c->refreshHz > 0 && out->holds) {
      out->fps = c->refreshHz;
      out->wholeFps = c->refreshHz;
    } else {
      float avg = c->reading[level].avgFps;
      out->fps = autoQualityRoundFps(avg);
      out->wholeFps = avg >= 1.0f && avg <= 100000.0f ? (int)(avg + 0.5f) : 1;
    }
  } else {
    out->fps = 0;
    out->wholeFps = 0;
  }
}

AutoQualityOffer autoQualityOfferNow(const AutoQualityOfferWhen *w) {
  if (w == NULL || w->qualityChosen) {
    return AUTO_QUALITY_OFFER_NEVER;
  }
  if (!w->view3dShowing || !w->canPause || !w->canMeasure ||
      w->qualityForced || w->otherBoxUp) {
    return AUTO_QUALITY_OFFER_LATER;
  }
  return AUTO_QUALITY_OFFER_NOW;
}

void autoQualityAskOf(bool inGame, bool firstTime, int choice,
                      AutoQualityAsk *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof *out);
  out->keepChoice = choice >= 0 && choice < VIEW3D_QUALITY_CHOICES
                        ? choice
                        : AUTO_QUALITY_MEDIUM;
  out->pauseLine = inGame;
  out->customLine = out->keepChoice == VIEW3D_QUALITY_CUSTOM;
  out->onceLine = firstTime;
}

AutoQualityEnd autoQualityEndOf(bool stopped, const AutoQualityOutcome *out) {
  if (stopped) {
    return AUTO_QUALITY_END_STOPPED;
  }
  return out != NULL && out->ok ? AUTO_QUALITY_END_SET
                                : AUTO_QUALITY_END_FAILED;
}

void autoQualityLastFormat(const AutoQualityLast *last, char *out,
                           size_t cap) {
  if (out == NULL || cap == 0) {
    return;
  }
  out[0] = '\0';
  if (last == NULL || !last->have) {
    return;
  }
  snprintf(out, cap, "%d,%d,%d,%d,%d,%d,%d", last->level, last->fps,
           last->width, last->height, last->refreshHz, last->holds ? 1 : 0,
           last->paced ? 1 : 0);
}

bool autoQualityLastParse(const char *text, AutoQualityLast *out) {
  int level = 0, fps = 0, width = 0, height = 0, refresh = 0, holds = 0,
      paced = 0;
  char extra = '\0';
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof *out);
  if (text == NULL ||
      sscanf(text, "%d,%d,%d,%d,%d,%d,%d%c", &level, &fps, &width, &height,
             &refresh, &holds, &paced, &extra) != 7) {
    return false;
  }
  if (level < 0 || level >= AUTO_QUALITY_LEVELS || fps < 0 || fps > 100000 ||
      width < 1 || height < 1 || width > 100000 || height > 100000 ||
      refresh < 0 || refresh > 10000) {
    return false;
  }
  out->have = true;
  out->level = level;
  out->fps = fps;
  out->width = width;
  out->height = height;
  out->refreshHz = refresh;
  out->holds = holds != 0;
  out->paced = paced != 0;
  return true;
}

void autoQualityLastRead(AutoQualityLast *out) {
  char buff[AUTO_QUALITY_LAST_TEXT];
  if (out == NULL) {
    return;
  }
  prefsGetString(AUTO_QUALITY_SECTION, AUTO_QUALITY_KEY, "", buff,
                 sizeof buff);
  autoQualityLastParse(buff, out);
}

void autoQualityLastWrite(const AutoQualityLast *last) {
  char buff[AUTO_QUALITY_LAST_TEXT];
  if (last == NULL) {
    return;
  }
  if (!last->have) {
    /* No check: a key that holds one is emptied, and no key is made. */
    prefsGetString(AUTO_QUALITY_SECTION, AUTO_QUALITY_KEY, "", buff,
                   sizeof buff);
    if (buff[0] != '\0') {
      prefsSetString(AUTO_QUALITY_SECTION, AUTO_QUALITY_KEY, "");
    }
    return;
  }
  autoQualityLastFormat(last, buff, sizeof buff);
  prefsSetString(AUTO_QUALITY_SECTION, AUTO_QUALITY_KEY, buff);
}

void autoQualityUndoKeep(AutoQualityUndo *u, const View3dQuality *q,
                         const AutoQualityLast *last) {
  if (u == NULL) {
    return;
  }
  memset(u, 0, sizeof *u);
  if (q != NULL) {
    u->quality = *q;
  } else {
    view3dQualityDefaults(&u->quality);
  }
  if (last != NULL) {
    u->last = *last;
  }
}

void autoQualityUndoApply(const AutoQualityUndo *u, View3dQuality *q,
                          AutoQualityLast *last) {
  if (u == NULL) {
    return;
  }
  if (q != NULL) {
    *q = u->quality;
    q->chosen = true;
  }
  if (last != NULL) {
    *last = u->last;
  }
}
