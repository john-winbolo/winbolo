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
 *Name:          3D Benchmark
 *Filename:      bench3d.c
 *Purpose:
 *  See bench3d.h.
 *********************************************************/

#include "bench3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BENCH3D_PI 3.14159265358979f

float bench3dWarmupSeconds(int length) {
  if (length == BENCH3D_CHECK) return 0.75f;
  return length == BENCH3D_FULL ? 3.0f : 1.5f;
}

float bench3dMeasureSeconds(int length) {
  if (length == BENCH3D_CHECK) return 2.25f;
  return length == BENCH3D_FULL ? 20.0f : 8.0f;
}

bool bench3dFrameCounts(float t, int length) {
  return t >= bench3dWarmupSeconds(length);
}

int bench3dPlanRuns(const bool *resTicked, int resCount,
                    const bool *skinTicked, int skinCount,
                    const bool *qualityTicked, int qualityCount,
                    Bench3dRun *out, int max) {
  int n = 0;
  if (resTicked == NULL || skinTicked == NULL || qualityTicked == NULL) {
    return 0;
  }
  for (int r = 0; r < resCount; r++) {
    if (!resTicked[r]) continue;
    for (int s = 0; s < skinCount; s++) {
      if (!skinTicked[s]) continue;
      for (int q = 0; q < qualityCount; q++) {
        if (!qualityTicked[q]) continue;
        if (out != NULL && n < max) {
          out[n].res = r;
          out[n].skin = s;
          out[n].quality = q;
        }
        n++;
      }
    }
  }
  return n;
}

int bench3dPlanSeconds(int runs, int length) {
  if (runs <= 0) return 0;
  float each = bench3dWarmupSeconds(length) + bench3dMeasureSeconds(length) +
               (float)BENCH3D_READY_ALLOW_S;
  return (int)ceilf(each * (float)runs);
}

int bench3dPlanMinutes(int runs, int length) {
  int seconds = bench3dPlanSeconds(runs, length);
  if (seconds <= 0) return 0;
  return (seconds + 59) / 60;
}

static int compareFloat(const void *a, const void *b) {
  float x = *(const float *)a, y = *(const float *)b;
  return (x > y) - (x < y);
}

bool bench3dStatsFrom(const float *frameMs, int count, Bench3dStats *out) {
  if (out == NULL) return false;
  memset(out, 0, sizeof *out);
  if (frameMs == NULL || count <= 0) return false;
  float *sorted = malloc((size_t)count * sizeof *sorted);
  if (sorted == NULL) return false;
  double total = 0.0;
  for (int i = 0; i < count; i++) {
    float ms = frameMs[i] > BENCH3D_SHORTEST_MS ? frameMs[i]
                                                : BENCH3D_SHORTEST_MS;
    sorted[i] = ms;
    total += ms;
  }
  qsort(sorted, (size_t)count, sizeof *sorted, compareFloat);
  out->frames = count;
  out->seconds = (float)(total / 1000.0);
  out->avgFps = (float)((double)count * 1000.0 / total);
  out->minFps = 1000.0f / sorted[count - 1];
  out->maxFps = 1000.0f / sorted[0];
  out->medianMs = (count % 2 == 1)
                      ? sorted[count / 2]
                      : 0.5f * (sorted[count / 2 - 1] + sorted[count / 2]);
  out->slowMs = sorted[(count * 19 + 19) / 20 - 1];
  int slowest = (count + 99) / 100;
  double slowTotal = 0.0;
  for (int i = count - slowest; i < count; i++) {
    slowTotal += sorted[i];
  }
  out->lowFps = (float)(1000.0 * (double)slowest / slowTotal);
  free(sorted);
  return true;
}

void bench3dPathFromBox(const int box[4], Bench3dPath *path) {
  if (path == NULL) return;
  float minX = 0.0f, minY = 0.0f, maxX = 255.0f, maxY = 255.0f;
  if (box != NULL && box[2] >= box[0] && box[3] >= box[1]) {
    minX = (float)box[0];
    minY = (float)box[1];
    maxX = (float)box[2];
    maxY = (float)box[3];
  }
  /* Square middles, a fifth of the box in from each side. */
  float inX = (maxX - minX) / 5.0f, inY = (maxY - minY) / 5.0f;
  path->fromX = minX + 0.5f + inX;
  path->fromY = maxY + 0.5f - inY;
  path->toX = maxX + 0.5f - inX;
  path->toY = minY + 0.5f + inY;
}

/* 0 at 0, 1 at 1, level at both ends. */
static float ease(float u) {
  if (u <= 0.0f) return 0.0f;
  if (u >= 1.0f) return 1.0f;
  return u * u * (3.0f - 2.0f * u);
}

static float wrapHeading(float h) {
  const float turn = 2.0f * BENCH3D_PI;
  h = fmodf(h, turn);
  if (h < 0.0f) h += turn;
  return h;
}

void bench3dPathAt(const Bench3dPath *path, float t, float length,
                   Bench3dCam *out) {
  if (path == NULL || out == NULL) return;
  float s = 0.0f;
  if (length > 0.0f) {
    if (t < 0.0f) t = 0.0f;
    if (t > length) t = length;
    s = t / length;
  }
  float dx = path->toX - path->fromX, dy = path->toY - path->fromY;
  /* Clockwise from north, and north is towards smaller y. */
  float heading = (dx != 0.0f || dy != 0.0f) ? atan2f(dx, -dy) : 0.0f;
  const float across = BENCH3D_PATH_ACROSS, turn = BENCH3D_PATH_TURN;
  if (s < across) {
    float u = s / across;
    out->x = path->fromX + dx * u;
    out->y = path->fromY + dy * u;
    out->slide = 0.0f;
    out->zoom = 1.0f;
    out->heading = wrapHeading(heading);
  } else if (s < across + turn) {
    float u = ease((s - across) / turn);
    out->x = path->toX;
    out->y = path->toY;
    out->slide = u;
    out->zoom = 1.0f + (BENCH3D_PATH_TOP_ZOOM - 1.0f) * u;
    out->heading = wrapHeading(heading + BENCH3D_PI * u);
  } else {
    float u = (s - across - turn) / (1.0f - across - turn);
    if (u > 1.0f) u = 1.0f;
    out->x = path->toX - dx * u;
    out->y = path->toY - dy * u;
    out->slide = 1.0f;
    out->zoom = BENCH3D_PATH_TOP_ZOOM;
    out->heading = wrapHeading(heading + BENCH3D_PI);
  }
}

void bench3dFormatGrouped(double value, char *out, size_t cap) {
  if (out == NULL || cap == 0) return;
  char raw[64];
  int len = snprintf(raw, sizeof raw, "%.0f", value);
  if (len < 0 || (size_t)len >= sizeof raw) {
    snprintf(out, cap, "%s", len < 0 ? "" : raw);
    return;
  }
  /* "-0" is 0. */
  if (strcmp(raw, "-0") == 0) {
    raw[0] = '0';
    raw[1] = '\0';
    len = 1;
  }
  int first = raw[0] == '-' ? 1 : 0;
  int digits = len - first;
  size_t o = 0;
  for (int i = 0; i < len && o + 1 < cap; i++) {
    int place = i - first;
    if (place > 0 && (digits - place) % 3 == 0) {
      if (o + 2 >= cap) break;
      out[o++] = ',';
    }
    out[o++] = raw[i];
  }
  out[o] = '\0';
}

int bench3dLastFinished(const Bench3dResult *rows, int count) {
  if (rows == NULL) return -1;
  for (int i = count - 1; i >= 0; i--) {
    if (rows[i].ok) return i;
  }
  return -1;
}

int bench3dLastFinishedOf(const Bench3dResult *rows, int count, int source) {
  if (rows == NULL) return -1;
  for (int i = count - 1; i >= 0; i--) {
    if (rows[i].ok && rows[i].source == source) return i;
  }
  return -1;
}

/* A row's cell; grouped is whether whole numbers have their thousands
   grouped, as the table and Markdown have them and CSV does not. */
static void rowCell(const Bench3dResult *r, int col, bool grouped, char *out,
                    size_t cap);

void bench3dCell(const Bench3dResult *r, int col, char *out, size_t cap) {
  rowCell(r, col, true, out, cap);
}

static void rowCell(const Bench3dResult *r, int col, bool grouped, char *out,
                    size_t cap) {
  if (out == NULL || cap == 0) return;
  out[0] = '\0';
  if (r == NULL) return;
  switch (col) {
    case BENCH3D_COL_RES:
      snprintf(out, cap, "%dx%d", r->width, r->height);
      return;
    case BENCH3D_COL_SKIN:
      snprintf(out, cap, "%s", r->skin);
      return;
    case BENCH3D_COL_QUALITY:
      snprintf(out, cap, "%s", r->quality);
      return;
    default:
      break;
  }
  if (!r->ok) {
    snprintf(out, cap, "-");
    return;
  }
  switch (col) {
    case BENCH3D_COL_AVG:       snprintf(out, cap, "%.1f", (double)r->stats.avgFps); break;
    case BENCH3D_COL_MIN:       snprintf(out, cap, "%.1f", (double)r->stats.minFps); break;
    case BENCH3D_COL_MAX:       snprintf(out, cap, "%.1f", (double)r->stats.maxFps); break;
    case BENCH3D_COL_LOW:       snprintf(out, cap, "%.1f", (double)r->stats.lowFps); break;
    case BENCH3D_COL_MEDIAN:    snprintf(out, cap, "%.2f", (double)r->stats.medianMs); break;
    case BENCH3D_COL_CPU:       snprintf(out, cap, "%.2f", (double)r->cpuMs); break;
    case BENCH3D_COL_WAIT:      snprintf(out, cap, "%.2f", (double)r->waitMs); break;
    case BENCH3D_COL_TRIANGLES:
    case BENCH3D_COL_DRAWS: {
      double n = col == BENCH3D_COL_TRIANGLES ? (double)r->triangles
                                              : (double)r->draws;
      if (grouped) {
        bench3dFormatGrouped(n, out, cap);
      } else {
        snprintf(out, cap, "%.0f", n);
      }
      break;
    }
    case BENCH3D_COL_READY:     snprintf(out, cap, "%.1f", (double)r->readyS); break;
    case BENCH3D_COL_VRAM:      snprintf(out, cap, "%.0f", (double)r->vramMb); break;
    default:                    break;
  }
}

/* Text added to a buffer that may run out, counting what it would have
 * taken, as snprintf does. */
typedef struct Text {
  char  *out;
  size_t cap;
  size_t len;
} Text;

static void textStart(Text *t, char *out, size_t cap) {
  t->out = out;
  t->cap = cap;
  t->len = 0;
  if (out != NULL && cap > 0) out[0] = '\0';
}

static void textAdd(Text *t, const char *s, size_t n) {
  if (t->out != NULL && t->len + 1 < t->cap) {
    size_t room = t->cap - 1 - t->len;
    size_t copy = n < room ? n : room;
    memcpy(t->out + t->len, s, copy);
    t->out[t->len + copy] = '\0';
  }
  t->len += n;
}

static void textPut(Text *t, const char *s) {
  textAdd(t, s, strlen(s));
}

static void textRepeat(Text *t, char c, int n) {
  for (int i = 0; i < n; i++) textAdd(t, &c, 1);
}

/* How many characters wide UTF-8 text is: its code points. */
static int textWidth(const char *s) {
  int w = 0;
  for (; *s != '\0'; s++) {
    if (((unsigned char)*s & 0xC0u) != 0x80u) w++;
  }
  return w;
}

/* A cell's text for Markdown: a '|' escaped, a line break a space. */
static void markdownCell(const char *in, char *out, size_t cap) {
  size_t o = 0;
  for (; *in != '\0' && o + 2 < cap; in++) {
    if (*in == '|') {
      out[o++] = '\\';
      out[o++] = '|';
    } else if (*in == '\n' || *in == '\r') {
      out[o++] = ' ';
    } else {
      out[o++] = *in;
    }
  }
  out[o] = '\0';
}

static bool isFigure(int col) {
  return col >= BENCH3D_COL_AVG;
}

/* The Markdown text of a row's cell. */
static void markdownRowCell(const Bench3dResult *r, int col, char *out,
                            size_t cap) {
  char raw[BENCH3D_TEXT * 2];
  if (!r->ok && col == BENCH3D_COL_AVG) {
    snprintf(raw, sizeof raw, "%s", r->error);
  } else {
    bench3dCell(r, col, raw, sizeof raw);
  }
  markdownCell(raw, out, cap);
}

size_t bench3dFormatMarkdown(const Bench3dHeader *h,
                             const char *const cols[BENCH3D_COLS],
                             const Bench3dResult *rows, int count,
                             char *out, size_t cap) {
  Text t;
  textStart(&t, out, cap);
  if (h != NULL && h->title != NULL) {
    textPut(&t, "**");
    textPut(&t, h->title);
    textPut(&t, "**\n\n");
  }
  if (h != NULL && h->count > 0) {
    for (int i = 0; i < h->count && i < BENCH3D_HEADER_MAX; i++) {
      textPut(&t, "- ");
      textPut(&t, h->label[i] != NULL ? h->label[i] : "");
      textPut(&t, ": ");
      textPut(&t, h->value[i] != NULL ? h->value[i] : "");
      textPut(&t, "\n");
    }
    textPut(&t, "\n");
  }
  if (rows == NULL || count < 0) count = 0;

  /* The widest of each column, the separator's three dashes at least. */
  int width[BENCH3D_COLS];
  char cell[BENCH3D_TEXT * 4];
  for (int c = 0; c < BENCH3D_COLS; c++) {
    markdownCell(cols[c] != NULL ? cols[c] : "", cell, sizeof cell);
    width[c] = textWidth(cell);
    if (width[c] < 3) width[c] = 3;
    for (int r = 0; r < count; r++) {
      markdownRowCell(&rows[r], c, cell, sizeof cell);
      int w = textWidth(cell);
      if (w > width[c]) width[c] = w;
    }
  }

  textPut(&t, "|");
  for (int c = 0; c < BENCH3D_COLS; c++) {
    markdownCell(cols[c] != NULL ? cols[c] : "", cell, sizeof cell);
    textPut(&t, " ");
    if (isFigure(c)) textRepeat(&t, ' ', width[c] - textWidth(cell));
    textPut(&t, cell);
    if (!isFigure(c)) textRepeat(&t, ' ', width[c] - textWidth(cell));
    textPut(&t, " |");
  }
  textPut(&t, "\n|");
  for (int c = 0; c < BENCH3D_COLS; c++) {
    /* Figures are set to the right. */
    textRepeat(&t, '-', isFigure(c) ? width[c] + 1 : width[c] + 2);
    textPut(&t, isFigure(c) ? ":|" : "|");
  }
  textPut(&t, "\n");
  for (int r = 0; r < count; r++) {
    textPut(&t, "|");
    for (int c = 0; c < BENCH3D_COLS; c++) {
      markdownRowCell(&rows[r], c, cell, sizeof cell);
      textPut(&t, " ");
      if (isFigure(c)) textRepeat(&t, ' ', width[c] - textWidth(cell));
      textPut(&t, cell);
      if (!isFigure(c)) textRepeat(&t, ' ', width[c] - textWidth(cell));
      textPut(&t, " |");
    }
    textPut(&t, "\n");
  }
  if (h != NULL && h->noteCount > 0) {
    textPut(&t, "\n");
    if (h->notesTitle != NULL) {
      textPut(&t, "**");
      textPut(&t, h->notesTitle);
      textPut(&t, "**\n\n");
    }
    for (int i = 0; i < h->noteCount && i < BENCH3D_NOTES_MAX; i++) {
      textPut(&t, "- ");
      textPut(&t, h->noteLabel[i] != NULL ? h->noteLabel[i] : "");
      textPut(&t, ": ");
      textPut(&t, h->noteValue[i] != NULL ? h->noteValue[i] : "");
      textPut(&t, "\n");
    }
  }
  return t.len;
}

/* A CSV field, quoted where it must be. */
static void csvField(Text *t, const char *s) {
  if (s == NULL) s = "";
  if (strpbrk(s, ",\"\r\n") == NULL) {
    textPut(t, s);
    return;
  }
  textPut(t, "\"");
  for (; *s != '\0'; s++) {
    if (*s == '"') textPut(t, "\"");
    textAdd(t, s, 1);
  }
  textPut(t, "\"");
}

size_t bench3dFormatCsv(const Bench3dHeader *h,
                        const char *const cols[BENCH3D_COLS],
                        const char *errorCol,
                        const Bench3dResult *rows, int count,
                        char *out, size_t cap) {
  Text t;
  textStart(&t, out, cap);
  if (h != NULL && h->title != NULL) {
    csvField(&t, h->title);
    textPut(&t, "\n");
  }
  if (h != NULL) {
    for (int i = 0; i < h->count && i < BENCH3D_HEADER_MAX; i++) {
      csvField(&t, h->label[i]);
      textPut(&t, ",");
      csvField(&t, h->value[i]);
      textPut(&t, "\n");
    }
  }
  textPut(&t, "\n");
  for (int c = 0; c < BENCH3D_COLS; c++) {
    csvField(&t, cols[c]);
    textPut(&t, ",");
  }
  csvField(&t, errorCol);
  textPut(&t, "\n");
  if (rows == NULL || count < 0) count = 0;
  char cell[BENCH3D_TEXT * 2];
  for (int r = 0; r < count; r++) {
    for (int c = 0; c < BENCH3D_COLS; c++) {
      if (!rows[r].ok && isFigure(c)) {
        cell[0] = '\0';
      } else {
        rowCell(&rows[r], c, false, cell, sizeof cell);
      }
      csvField(&t, cell);
      textPut(&t, ",");
    }
    csvField(&t, rows[r].ok ? "" : rows[r].error);
    textPut(&t, "\n");
  }
  if (h != NULL && h->noteCount > 0) {
    textPut(&t, "\n");
    if (h->notesTitle != NULL) {
      csvField(&t, h->notesTitle);
      textPut(&t, "\n");
    }
    for (int i = 0; i < h->noteCount && i < BENCH3D_NOTES_MAX; i++) {
      csvField(&t, h->noteLabel[i]);
      textPut(&t, ",");
      csvField(&t, h->noteValue[i]);
      textPut(&t, "\n");
    }
  }
  return t.len;
}

void bench3dPopupAsk(Bench3dPopup *p) {
  if (p->state == BENCH3D_POPUP_CLOSED) p->state = BENCH3D_POPUP_OPENING;
}

bool bench3dPopupWantsOpen(const Bench3dPopup *p) {
  return p->state == BENCH3D_POPUP_OPENING ||
         p->state == BENCH3D_POPUP_RUNNING;
}

bool bench3dPopupStep(Bench3dPopup *p, bool drawn, bool closeAsked) {
  if (p->state == BENCH3D_POPUP_CLOSED) return false;
  /* Not drawn: its X, or another box took its place (or would not let it
     open). Either way it is closed, as by its Close button. */
  if (!drawn || closeAsked) {
    p->state = BENCH3D_POPUP_CLOSED;
    return true;
  }
  p->state = BENCH3D_POPUP_OPEN;
  return false;
}

void bench3dPopupRunStarted(Bench3dPopup *p) {
  if (p->state != BENCH3D_POPUP_CLOSED) p->state = BENCH3D_POPUP_RUNNING;
}

bool bench3dPopupIsUp(const Bench3dPopup *p) {
  return p->state != BENCH3D_POPUP_CLOSED;
}

void bench3dPopupForget(Bench3dPopup *p) {
  p->state = BENCH3D_POPUP_CLOSED;
}
