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
 *Name:          3D Benchmark Recording
 *Filename:      bench3d_play.c
 *Purpose:
 *  See bench3d_play.h.
 *********************************************************/

#include "bench3d_play.h"

#include <math.h>
#include <string.h>

#define PLAY_PI 3.14159265358979f
/* The longest line of a description that is read; the rest of a longer one
 * is left out. */
#define PLAY_LINE_MAX 256
#define PLAY_WORDS_MAX 12
/* The fewest measured frames that make a run. */
#define PLAY_FRAMES_MIN 10

int bench3dSourcePlayed(int asked, int why) {
  return (asked == BENCH3D_SOURCE_RECORDING && why == BENCH3D_REC_OK)
             ? BENCH3D_SOURCE_RECORDING
             : BENCH3D_SOURCE_SCENE;
}

bool bench3dSourcesComparable(int a, int b) {
  return a == b && a >= 0 && a < BENCH3D_SOURCES;
}

void bench3dPlayDefaults(Bench3dPlay *p) {
  if (p == NULL) return;
  memset(p, 0, sizeof *p);
  p->spanTicks[BENCH3D_QUICK] = BENCH3D_STEP_REAL;
  p->spanTicks[BENCH3D_FULL] = BENCH3D_STEP_REAL;
  p->spanTicks[BENCH3D_CHECK] = BENCH3D_STEP_REAL;
  p->keyCount = 1;
  p->keys[0].t = 0.0f;
  p->keys[0].slot = 0;
  p->keys[0].slide = BENCH3D_PLAY_DEFAULT_SLIDE;
  p->keys[0].zoom = BENCH3D_PLAY_DEFAULT_ZOOM;
  p->keys[0].glide = 0.0f;
}

/* A number written with digits and at most one point, whatever the
 * computer's language makes of a comma: "12", "-3.5", ".25". */
static bool readNumber(const char *word, float *out) {
  const char *c = word;
  bool negative = false, any = false;
  double value = 0.0, place = 0.1;
  if (*c == '-' || *c == '+') {
    negative = *c == '-';
    c++;
  }
  for (; *c >= '0' && *c <= '9'; c++) {
    value = value * 10.0 + (double)(*c - '0');
    any = true;
  }
  if (*c == '.') {
    c++;
    for (; *c >= '0' && *c <= '9'; c++) {
      value += (double)(*c - '0') * place;
      place *= 0.1;
      any = true;
    }
  }
  if (!any || *c != '\0' || value > 1.0e6) return false;
  *out = (float)(negative ? -value : value);
  return true;
}

static bool readWhole(const char *word, int *out) {
  float value = 0.0f;
  if (!readNumber(word, &value) || value != floorf(value)) return false;
  *out = (int)value;
  return true;
}

static bool readTilt(const char *word, float *out) {
  if (strcmp(word, "chase") == 0) {
    *out = 0.0f;
    return true;
  }
  if (strcmp(word, "top") == 0) {
    *out = 1.0f;
    return true;
  }
  return readNumber(word, out) && *out >= 0.0f && *out <= 1.0f;
}

static bool readZoom(const char *word, float *out) {
  return readNumber(word, out) && *out >= 0.2f && *out <= 16.0f;
}

/* "quick FROM TO [TICKS]", "full ..." or "check ...". TICKS is "real" or 0
   for the game's own speed, which it is when left out. */
static bool readSpan(Bench3dPlay *p, int length, char **words, int count) {
  float from = 0.0f, to = 0.0f;
  int ticks = BENCH3D_STEP_REAL;
  if (count < 3 || count > 4 || !readNumber(words[1], &from) ||
      !readNumber(words[2], &to) || from < 0.0f || to <= from) {
    return false;
  }
  if (count == 4 && strcmp(words[3], "real") != 0 &&
      (!readWhole(words[3], &ticks) || ticks < 0 ||
       ticks > BENCH3D_STEP_TICKS_MAX)) {
    return false;
  }
  p->haveSpan[length] = true;
  p->spanFrom[length] = from;
  p->spanTo[length] = to;
  p->spanTicks[length] = ticks;
  return true;
}

/* "camera TIME follow SLOT TILT ZOOM [GLIDE]" or
 * "camera TIME look X Y FACING TILT ZOOM [GLIDE]". */
static bool readKey(char **words, int count, Bench3dPlayKey *key) {
  memset(key, 0, sizeof *key);
  key->slot = -1;
  key->glide = BENCH3D_PLAY_DEFAULT_GLIDE;
  if (count < 3 || !readNumber(words[1], &key->t) || key->t < 0.0f) {
    return false;
  }
  int at = 3;
  if (strcmp(words[2], "follow") == 0) {
    if (count < 6 || count > 7 || !readWhole(words[at], &key->slot) ||
        key->slot < 0 || key->slot > 15) {
      return false;
    }
    at++;
  } else if (strcmp(words[2], "look") == 0) {
    float degrees = 0.0f;
    if (count < 8 || count > 9 || !readNumber(words[at], &key->x) ||
        !readNumber(words[at + 1], &key->y) ||
        !readNumber(words[at + 2], &degrees) || key->x < 0.0f ||
        key->x > 256.0f || key->y < 0.0f || key->y > 256.0f) {
      return false;
    }
    degrees = fmodf(degrees, 360.0f);
    if (degrees < 0.0f) degrees += 360.0f;
    key->heading = degrees * PLAY_PI / 180.0f;
    at += 3;
  } else {
    return false;
  }
  if (!readTilt(words[at], &key->slide) || !readZoom(words[at + 1], &key->zoom)) {
    return false;
  }
  at += 2;
  if (at < count &&
      (!readNumber(words[at], &key->glide) || key->glide < 0.0f)) {
    return false;
  }
  return true;
}

/* One line, already cut from the text and ended. False when it says
 * something that cannot be read. */
static bool readLine(char *line, Bench3dPlay *p, Bench3dPlayKey *keys,
                     int *keyCount) {
  char *words[PLAY_WORDS_MAX];
  int count = 0;
  char *c = line;
  while (*c == ' ' || *c == '\t') c++;
  if (*c == '\0' || *c == '#') return true;
  if (strncmp(c, "name", 4) == 0 && (c[4] == ' ' || c[4] == '\t')) {
    c += 4;
    while (*c == ' ' || *c == '\t') c++;
    size_t n = strlen(c);
    while (n > 0 && (c[n - 1] == ' ' || c[n - 1] == '\t')) n--;
    if (n >= sizeof p->name) n = sizeof p->name - 1;
    memcpy(p->name, c, n);
    p->name[n] = '\0';
    return true;
  }
  while (*c != '\0') {
    if (count >= PLAY_WORDS_MAX) return false;
    words[count++] = c;
    while (*c != '\0' && *c != ' ' && *c != '\t') c++;
    if (*c != '\0') *c++ = '\0';
    while (*c == ' ' || *c == '\t') c++;
  }
  if (strcmp(words[0], "quick") == 0) {
    return readSpan(p, BENCH3D_QUICK, words, count);
  }
  if (strcmp(words[0], "full") == 0) {
    return readSpan(p, BENCH3D_FULL, words, count);
  }
  if (strcmp(words[0], "check") == 0) {
    return readSpan(p, BENCH3D_CHECK, words, count);
  }
  if (strcmp(words[0], "camera") == 0) {
    if (*keyCount >= BENCH3D_PLAY_KEYS_MAX) return false;
    if (!readKey(words, count, &keys[*keyCount])) return false;
    (*keyCount)++;
    return true;
  }
  return false;
}

int bench3dPlayParse(const char *text, size_t len, Bench3dPlay *p,
                     int *badLine) {
  if (badLine != NULL) *badLine = 0;
  if (p == NULL) return 0;
  bench3dPlayDefaults(p);
  if (text == NULL || len == 0) return 0;

  Bench3dPlayKey keys[BENCH3D_PLAY_KEYS_MAX];
  int keyCount = 0, bad = 0, lineNumber = 0;
  size_t at = 0;
  while (at < len) {
    char line[PLAY_LINE_MAX];
    size_t n = 0;
    bool cut = false;
    while (at < len && text[at] != '\n') {
      char c = text[at++];
      if (c == '\r' || c == '\0') continue;
      if (n + 1 < sizeof line) {
        line[n++] = c;
      } else {
        cut = true;
      }
    }
    if (at < len) at++; /* the line's end */
    line[n] = '\0';
    lineNumber++;
    if (cut || !readLine(line, p, keys, &keyCount)) {
      bad++;
      if (badLine != NULL && *badLine == 0) *badLine = lineNumber;
    }
  }
  if (keyCount > 0) {
    /* In order of time, lines of one time staying in the order written. */
    for (int i = 1; i < keyCount; i++) {
      Bench3dPlayKey key = keys[i];
      int j = i - 1;
      while (j >= 0 && keys[j].t > key.t) {
        keys[j + 1] = keys[j];
        j--;
      }
      keys[j + 1] = key;
    }
    memcpy(p->keys, keys, (size_t)keyCount * sizeof *keys);
    p->keyCount = keyCount;
  }
  return bad;
}

bool bench3dPlaySpan(const Bench3dPlay *p, int length, uint32_t totalMs,
                     Bench3dSpan *out) {
  if (out == NULL) return false;
  memset(out, 0, sizeof *out);
  if (p == NULL || totalMs < BENCH3D_SPAN_SHORTEST_MS) return false;
  if (length != BENCH3D_FULL && length != BENCH3D_CHECK) length = BENCH3D_QUICK;
  /* The check with no span of its own is a short part of Quick's. */
  if (length == BENCH3D_CHECK && !p->haveSpan[BENCH3D_CHECK]) {
    Bench3dSpan quick;
    if (!bench3dPlaySpan(p, BENCH3D_QUICK, totalMs, &quick)) return false;
    Bench3dPlay inside = *p;
    uint32_t most =
        (uint32_t)(bench3dMeasureSeconds(BENCH3D_CHECK) * 1000.0f + 0.5f);
    uint32_t span = quick.toMs - quick.fromMs;
    uint32_t from = quick.fromMs + (span > most ? (span - most) / 2 : 0);
    inside.haveSpan[BENCH3D_CHECK] = true;
    inside.spanFrom[BENCH3D_CHECK] = (float)from / 1000.0f;
    inside.spanTo[BENCH3D_CHECK] =
        (float)(from + (span < most ? span : most)) / 1000.0f;
    inside.spanTicks[BENCH3D_CHECK] = quick.stepTicks;
    return bench3dPlaySpan(&inside, BENCH3D_CHECK, totalMs, out);
  }
  int ticks = p->spanTicks[length];
  if (ticks < 0) ticks = BENCH3D_STEP_REAL;
  if (ticks > BENCH3D_STEP_TICKS_MAX) ticks = BENCH3D_STEP_TICKS_MAX;
  const bool real = ticks == BENCH3D_STEP_REAL;
  /* At the game's own speed the grain is a tick. */
  const uint32_t stepMs = (uint32_t)(real ? 1 : ticks) * BENCH3D_TICK_MS;
  const uint32_t warmMs = (uint32_t)(bench3dWarmupSeconds(length) * 1000.0f);
  /* The last whole tick of the recording. */
  const uint32_t endMs = totalMs / BENCH3D_TICK_MS * BENCH3D_TICK_MS;

  uint32_t fromMs = 0, toMs = 0;
  bool given = p->haveSpan[length];
  if (given) {
    fromMs = (uint32_t)(p->spanFrom[length] * 1000.0f + 0.5f);
    toMs = (uint32_t)(p->spanTo[length] * 1000.0f + 0.5f);
    if (toMs > endMs) toMs = endMs;
    /* A span that is not in this recording (a description left beside
       another recording) is not used. */
    if (fromMs + stepMs * PLAY_FRAMES_MIN > toMs) given = false;
  }
  if (!given) {
    uint32_t most = (uint32_t)(bench3dMeasureSeconds(length) * 1000.0f + 0.5f);
    uint32_t lead = warmMs < endMs / 2 ? warmMs : endMs / 2;
    uint32_t room = endMs - lead;
    uint32_t span = room < most ? room : most;
    /* Full from where the warm-up ends; Quick from the recording's middle. */
    fromMs = length == BENCH3D_FULL ? lead : lead + (room - span) / 2;
    toMs = fromMs + span;
  }
  fromMs = fromMs / BENCH3D_TICK_MS * BENCH3D_TICK_MS;
  int frames = (int)((toMs - fromMs) / stepMs);
  if (frames < PLAY_FRAMES_MIN) return false;
  if (real) {
    /* As much of the game as the span gives, from the warm-up's first
       moment to the measured part's last, in whole ticks. */
    uint32_t warm = warmMs / BENCH3D_TICK_MS * BENCH3D_TICK_MS;
    if (warm > fromMs) warm = fromMs;
    out->stepTicks = BENCH3D_STEP_REAL;
    out->seekMs = fromMs - warm;
    out->fromMs = fromMs;
    out->toMs = toMs / BENCH3D_TICK_MS * BENCH3D_TICK_MS;
    return true;
  }
  int warmup = (int)(warmMs / stepMs);
  if ((uint32_t)warmup * stepMs > fromMs) warmup = (int)(fromMs / stepMs);

  out->stepTicks = ticks;
  out->warmupFrames = warmup;
  out->measureFrames = frames;
  out->seekMs = fromMs - (uint32_t)warmup * stepMs;
  out->fromMs = fromMs;
  out->toMs = fromMs + (uint32_t)(frames - 1) * stepMs;
  return true;
}

bool bench3dSpanRealTime(const Bench3dSpan *s) {
  return s != NULL && s->stepTicks == BENCH3D_STEP_REAL;
}

float bench3dSpanSeconds(const Bench3dSpan *s) {
  if (s == NULL || s->toMs < s->seekMs) return 0.0f;
  if (bench3dSpanRealTime(s)) return (float)(s->toMs - s->seekMs) / 1000.0f;
  return (float)bench3dSpanFrames(s) * bench3dSpanStepSeconds(s);
}

int bench3dSpanFrames(const Bench3dSpan *s) {
  return s != NULL ? s->warmupFrames + s->measureFrames : 0;
}

uint32_t bench3dSpanFrameMs(const Bench3dSpan *s, int frame) {
  if (s == NULL) return 0;
  int last = bench3dSpanFrames(s) - 1;
  if (frame > last) frame = last;
  if (frame < 0) frame = 0;
  return s->seekMs +
         (uint32_t)frame * (uint32_t)s->stepTicks * BENCH3D_TICK_MS;
}

float bench3dSpanStepSeconds(const Bench3dSpan *s) {
  return s != NULL ? (float)(s->stepTicks * BENCH3D_TICK_MS) / 1000.0f : 0.0f;
}

int bench3dSpanPlanSeconds(const Bench3dSpan *s, int runs) {
  if (s == NULL || runs <= 0) return 0;
  float play = bench3dSpanRealTime(s)
                   ? bench3dSpanSeconds(s)
                   : (float)bench3dSpanFrames(s) / (float)BENCH3D_SPAN_PLAN_FPS;
  float each = play + (float)BENCH3D_READY_ALLOW_S;
  return (int)ceilf(each * (float)runs);
}

void bench3dPlayClockStart(const Bench3dSpan *s, Bench3dPlayClock *c) {
  if (c == NULL) return;
  c->tickMs = s != NULL ? s->seekMs : 0;
  c->ms = (double)c->tickMs;
}

int bench3dPlayClockStep(const Bench3dSpan *s, Bench3dPlayClock *c,
                         float elapsedS, float *worldS) {
  if (worldS != NULL) *worldS = 0.0f;
  if (s == NULL || c == NULL) return 0;
  /* A frame's time, held to what one frame may catch up: a long frame (a
     slow computer, or the window held up) moves the game on by no more. */
  double ms = elapsedS > 0.0f ? (double)elapsedS * 1000.0 : 0.0;
  const double most = (double)(BENCH3D_STEP_TICKS_MAX * BENCH3D_TICK_MS);
  if (ms > most) ms = most;
  double to = c->ms + ms;
  if (to > (double)s->toMs) to = (double)s->toMs;
  if (to < c->ms) to = c->ms;
  if (worldS != NULL) *worldS = (float)((to - c->ms) / 1000.0);
  c->ms = to;
  uint32_t tick = (uint32_t)to / BENCH3D_TICK_MS * BENCH3D_TICK_MS;
  int ticks = 0;
  if (tick > c->tickMs) {
    ticks = (int)((tick - c->tickMs) / BENCH3D_TICK_MS);
    c->tickMs = tick;
  }
  return ticks;
}

bool bench3dPlayClockDone(const Bench3dSpan *s, const Bench3dPlayClock *c) {
  return s == NULL || c == NULL || c->ms >= (double)s->toMs;
}

bool bench3dPlayClockMeasures(const Bench3dSpan *s, const Bench3dPlayClock *c) {
  return s != NULL && c != NULL && c->ms >= (double)s->fromMs;
}

/* 0 at 0, 1 at 1, level at both ends. */
static float playEase(float u) {
  if (u <= 0.0f) return 0.0f;
  if (u >= 1.0f) return 1.0f;
  return u * u * (3.0f - 2.0f * u);
}

void bench3dPlayCamAt(const Bench3dPlay *p, float t, Bench3dPlayCam *out) {
  if (out == NULL) return;
  memset(out, 0, sizeof *out);
  out->fromSlot = out->toSlot = -1;
  out->share = 1.0f;
  out->zoom = BENCH3D_PLAY_DEFAULT_ZOOM;
  if (p == NULL || p->keyCount < 1) return;
  int at = 0;
  for (int i = 1; i < p->keyCount && i < BENCH3D_PLAY_KEYS_MAX; i++) {
    if (p->keys[i].t <= t) at = i;
  }
  const Bench3dPlayKey *to = &p->keys[at];
  const Bench3dPlayKey *from = at > 0 ? &p->keys[at - 1] : to;
  float share = 1.0f;
  if (at > 0 && to->glide > 0.0f) {
    share = playEase((t - to->t) / to->glide);
  }
  out->fromSlot = from->slot;
  out->fromX = from->x;
  out->fromY = from->y;
  out->fromHeading = from->heading;
  out->toSlot = to->slot;
  out->toX = to->x;
  out->toY = to->y;
  out->toHeading = to->heading;
  out->share = share;
  out->slide = from->slide + (to->slide - from->slide) * share;
  out->zoom = from->zoom + (to->zoom - from->zoom) * share;
}
