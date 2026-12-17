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
 *Name:          GPU fdinfo
 *Filename:      gpu_fdinfo.c
 *Purpose:
 *  See gpu_fdinfo.h.
 *********************************************************/

#include "gpu_fdinfo.h"

#include <string.h>

/* Copies at most len characters of s as a name. */
static void nameCopy(char *out, const char *s, size_t len) {
  if (len >= GPU_FDINFO_NAME) len = GPU_FDINFO_NAME - 1;
  memcpy(out, s, len);
  out[len] = '\0';
}

static bool startsWith(const char *s, size_t len, const char *prefix,
                       size_t *prefixLen) {
  size_t n = strlen(prefix);
  if (len < n || memcmp(s, prefix, n) != 0) return false;
  *prefixLen = n;
  return true;
}

/* A number at the start of v and, for a memory value, its unit: none for
 * bytes, KiB, MiB or GiB. False for no digits, or a memory value with
 * another unit. */
static bool readNumber(const char *v, size_t len, uint64_t *out,
                       bool memory) {
  size_t i = 0;
  uint64_t n = 0;
  if (len == 0 || v[0] < '0' || v[0] > '9') return false;
  while (i < len && v[i] >= '0' && v[i] <= '9') {
    n = n * 10u + (uint64_t)(v[i] - '0');
    i++;
  }
  while (i < len && (v[i] == ' ' || v[i] == '\t')) i++;
  if (memory) {
    if (i + 3 <= len && memcmp(v + i, "KiB", 3) == 0) {
      n *= 1024u;
    } else if (i + 3 <= len && memcmp(v + i, "MiB", 3) == 0) {
      n *= 1024u * 1024u;
    } else if (i + 3 <= len && memcmp(v + i, "GiB", 3) == 0) {
      n *= 1024u * 1024u * 1024u;
    } else if (i < len) {
      return false;
    }
  }
  *out = n;
  return true;
}

static GpuFdinfoEngine *engineFor(GpuFdinfo *f, const char *name,
                                  size_t len) {
  char key[GPU_FDINFO_NAME];
  nameCopy(key, name, len);
  for (int i = 0; i < f->engineCount; i++) {
    if (strcmp(f->engine[i].name, key) == 0) return &f->engine[i];
  }
  if (f->engineCount >= GPU_FDINFO_ENGINES) return NULL;
  GpuFdinfoEngine *e = &f->engine[f->engineCount++];
  memset(e, 0, sizeof *e);
  memcpy(e->name, key, sizeof key);
  return e;
}

static GpuFdinfoRegion *regionFor(GpuFdinfo *f, const char *name,
                                  size_t len) {
  char key[GPU_FDINFO_NAME];
  nameCopy(key, name, len);
  for (int i = 0; i < f->regionCount; i++) {
    if (strcmp(f->region[i].name, key) == 0) return &f->region[i];
  }
  if (f->regionCount >= GPU_FDINFO_REGIONS) return NULL;
  GpuFdinfoRegion *r = &f->region[f->regionCount++];
  memset(r, 0, sizeof *r);
  memcpy(r->name, key, sizeof key);
  return r;
}

/* One "key: value" line. */
static void parseLine(GpuFdinfo *f, const char *key, size_t keyLen,
                      const char *v, size_t vLen, bool *driver) {
  size_t p = 0;
  uint64_t n = 0;
  if (keyLen == 10 && memcmp(key, "drm-driver", 10) == 0) {
    nameCopy(f->driver, v, vLen);
    *driver = vLen > 0;
  } else if (keyLen == 8 && memcmp(key, "drm-pdev", 8) == 0) {
    nameCopy(f->pdev, v, vLen);
  } else if (keyLen == 13 && memcmp(key, "drm-client-id", 13) == 0) {
    if (readNumber(v, vLen, &n, false)) {
      f->clientId = n;
      f->haveClientId = true;
    }
  } else if (startsWith(key, keyLen, "drm-engine-capacity-", &p)) {
    /* How many of the engine there are: not an engine. */
  } else if (startsWith(key, keyLen, "drm-engine-", &p)) {
    GpuFdinfoEngine *e;
    if (p < keyLen && readNumber(v, vLen, &n, false) &&
        (e = engineFor(f, key + p, keyLen - p)) != NULL) {
      e->ns = n;
      e->haveNs = true;
    }
  } else if (startsWith(key, keyLen, "drm-total-cycles-", &p)) {
    GpuFdinfoEngine *e;
    if (p < keyLen && readNumber(v, vLen, &n, false) &&
        (e = engineFor(f, key + p, keyLen - p)) != NULL) {
      e->totalCycles = n;
    }
  } else if (startsWith(key, keyLen, "drm-cycles-", &p)) {
    GpuFdinfoEngine *e;
    if (p < keyLen && readNumber(v, vLen, &n, false) &&
        (e = engineFor(f, key + p, keyLen - p)) != NULL) {
      e->cycles = n;
      e->haveCycles = true;
    }
  } else if (startsWith(key, keyLen, "drm-total-", &p) ||
             startsWith(key, keyLen, "drm-memory-", &p)) {
    GpuFdinfoRegion *r;
    if (p < keyLen && readNumber(v, vLen, &n, true) &&
        (r = regionFor(f, key + p, keyLen - p)) != NULL) {
      r->total = n;
      r->haveTotal = true;
    }
  } else if (startsWith(key, keyLen, "drm-resident-", &p)) {
    GpuFdinfoRegion *r;
    if (p < keyLen && readNumber(v, vLen, &n, true) &&
        (r = regionFor(f, key + p, keyLen - p)) != NULL) {
      r->resident = n;
      r->haveResident = true;
    }
  }
}

bool gpuFdinfoParse(const char *text, size_t len, GpuFdinfo *out) {
  bool driver = false;
  size_t i = 0;
  memset(out, 0, sizeof *out);
  if (text == NULL) return false;
  while (i < len) {
    size_t start = i, end, colon;
    while (i < len && text[i] != '\n') i++;
    end = i;
    if (i < len) i++;
    for (colon = start; colon < end && text[colon] != ':'; colon++) {
    }
    if (colon >= end) continue;
    size_t keyEnd = colon;
    while (keyEnd > start && (text[keyEnd - 1] == ' ' || text[keyEnd - 1] == '\t')) {
      keyEnd--;
    }
    size_t v = colon + 1;
    while (v < end && (text[v] == ' ' || text[v] == '\t')) v++;
    size_t vEnd = end;
    while (vEnd > v && (text[vEnd - 1] == ' ' || text[vEnd - 1] == '\t' ||
                        text[vEnd - 1] == '\r')) {
      vEnd--;
    }
    parseLine(out, text + start, keyEnd - start, text + v, vEnd - v, &driver);
  }
  return driver;
}

int gpuFdinfoSum(const GpuFdinfo *clients, int count, GpuFdinfo *cards,
                 int maxCards) {
  /* The clients already added, by card and id. */
  enum { SEEN_MAX = 64 };
  struct { int card; uint64_t id; } seen[SEEN_MAX];
  int seenCount = 0, cardCount = 0;
  for (int c = 0; c < count; c++) {
    const GpuFdinfo *cl = &clients[c];
    int k;
    for (k = 0; k < cardCount; k++) {
      if (strcmp(cards[k].driver, cl->driver) == 0 &&
          strcmp(cards[k].pdev, cl->pdev) == 0) {
        break;
      }
    }
    if (k == cardCount) {
      if (cardCount >= maxCards) continue;
      memset(&cards[k], 0, sizeof cards[k]);
      memcpy(cards[k].driver, cl->driver, sizeof cl->driver);
      memcpy(cards[k].pdev, cl->pdev, sizeof cl->pdev);
      cardCount++;
    }
    if (cl->haveClientId) {
      bool dup = false;
      for (int s = 0; s < seenCount; s++) {
        if (seen[s].card == k && seen[s].id == cl->clientId) dup = true;
      }
      if (dup) continue;
      if (seenCount < SEEN_MAX) {
        seen[seenCount].card = k;
        seen[seenCount].id = cl->clientId;
        seenCount++;
      }
    }
    GpuFdinfo *card = &cards[k];
    for (int e = 0; e < cl->engineCount; e++) {
      const GpuFdinfoEngine *from = &cl->engine[e];
      GpuFdinfoEngine *to = engineFor(card, from->name, strlen(from->name));
      if (to == NULL) continue;
      to->haveNs = to->haveNs || from->haveNs;
      to->ns += from->ns;
      to->haveCycles = to->haveCycles || from->haveCycles;
      to->cycles += from->cycles;
      /* All cycles is the engine's clock, the same for every client. */
      if (from->totalCycles > to->totalCycles) {
        to->totalCycles = from->totalCycles;
      }
    }
    for (int r = 0; r < cl->regionCount; r++) {
      const GpuFdinfoRegion *from = &cl->region[r];
      GpuFdinfoRegion *to = regionFor(card, from->name, strlen(from->name));
      if (to == NULL) continue;
      /* A client with no resident figure counts its total as resident, so
       * clients of a driver that gives both and of one that gives totals
       * alone add up alike. */
      to->haveTotal = to->haveTotal || from->haveTotal;
      to->total += from->haveTotal ? from->total : from->resident;
      to->haveResident =
          to->haveResident || from->haveResident || from->haveTotal;
      to->resident += from->haveResident ? from->resident : from->total;
    }
  }
  return cardCount;
}

static bool isLocalRegion(const char *name) {
  return strncmp(name, "vram", 4) == 0 || strncmp(name, "local", 5) == 0;
}

static bool isSharedRegion(const char *name) {
  return strcmp(name, "gtt") == 0 || strcmp(name, "cpu") == 0 ||
         strncmp(name, "system", 6) == 0;
}

static bool regionBytes(const GpuFdinfo *card, bool (*kind)(const char *),
                        uint64_t *bytes) {
  bool have = false;
  uint64_t sum = 0;
  if (card == NULL) return false;
  for (int i = 0; i < card->regionCount; i++) {
    const GpuFdinfoRegion *r = &card->region[i];
    if (!kind(r->name)) continue;
    if (r->haveResident) {
      sum += r->resident;
      have = true;
    } else if (r->haveTotal) {
      sum += r->total;
      have = true;
    }
  }
  if (bytes != NULL) *bytes = have ? sum : 0;
  return have;
}

bool gpuFdinfoLocalBytes(const GpuFdinfo *card, uint64_t *bytes) {
  return regionBytes(card, isLocalRegion, bytes);
}

bool gpuFdinfoSharedBytes(const GpuFdinfo *card, uint64_t *bytes) {
  return regionBytes(card, isSharedRegion, bytes);
}

int gpuFdinfoPickCard(const GpuFdinfo *cards, int count) {
  int best = -1;
  uint64_t bestBytes = 0;
  for (int i = 0; i < count; i++) {
    uint64_t local = 0, shared = 0;
    gpuFdinfoLocalBytes(&cards[i], &local);
    gpuFdinfoSharedBytes(&cards[i], &shared);
    if (best < 0 || local + shared > bestBytes) {
      best = i;
      bestBytes = local + shared;
    }
  }
  return best;
}

int gpuFdinfoMainEngine(const GpuFdinfo *card) {
  static const char *const names[] = { "gfx", "render", "rcs", "gpu" };
  if (card == NULL || card->engineCount == 0) return -1;
  for (size_t n = 0; n < sizeof names / sizeof names[0]; n++) {
    for (int i = 0; i < card->engineCount; i++) {
      if (strcmp(card->engine[i].name, names[n]) == 0) return i;
    }
  }
  return 0;
}

bool gpuFdinfoUsage(const GpuFdinfo *before, const GpuFdinfo *after,
                    uint64_t wallNs, float *pct) {
  int e = gpuFdinfoMainEngine(after);
  const GpuFdinfoEngine *now, *was = NULL;
  double share;
  if (pct != NULL) *pct = 0.0f;
  if (before == NULL || e < 0) return false;
  now = &after->engine[e];
  for (int i = 0; i < before->engineCount; i++) {
    if (strcmp(before->engine[i].name, now->name) == 0) {
      was = &before->engine[i];
    }
  }
  if (was == NULL) return false;
  if (now->haveCycles && was->haveCycles && now->totalCycles > 0) {
    if (now->cycles < was->cycles || now->totalCycles <= was->totalCycles) {
      return false;
    }
    share = (double)(now->cycles - was->cycles) /
            (double)(now->totalCycles - was->totalCycles);
  } else if (now->haveNs && was->haveNs) {
    if (wallNs == 0 || now->ns < was->ns) return false;
    share = (double)(now->ns - was->ns) / (double)wallNs;
  } else {
    return false;
  }
  share *= 100.0;
  if (share > 100.0) share = 100.0;
  if (pct != NULL) *pct = (float)share;
  return true;
}
