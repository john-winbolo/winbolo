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
 * Name:          display_mode.c
 * Purpose:       The game window's full screen kind, the parts with no
 *                window (see display_mode.h).
 *********************************************************/

#include "display_mode.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../common/prefs.h"

int displayModeRefreshKey(float refresh) {
    if (!(refresh > 0.0f)) {
        return 0;
    }
    return (int)lroundf(refresh * 100.0f);
}

bool displayModeSame(const DisplayModeEntry *a, const DisplayModeEntry *b) {
    return a->w == b->w && a->h == b->h &&
           displayModeRefreshKey(a->refresh) == displayModeRefreshKey(b->refresh);
}

/* Largest first: area, then width, then refresh rate. */
static int modeOrder(const void *pa, const void *pb) {
    const DisplayModeEntry *a = (const DisplayModeEntry *)pa;
    const DisplayModeEntry *b = (const DisplayModeEntry *)pb;
    long long areaA = (long long)a->w * a->h;
    long long areaB = (long long)b->w * b->h;
    int ra, rb;
    if (areaA != areaB) return areaA > areaB ? -1 : 1;
    if (a->w != b->w) return a->w > b->w ? -1 : 1;
    ra = displayModeRefreshKey(a->refresh);
    rb = displayModeRefreshKey(b->refresh);
    if (ra != rb) return ra > rb ? -1 : 1;
    /* Equal for the list: the lowest density first, the one kept. */
    if (a->density != b->density) return a->density < b->density ? -1 : 1;
    return 0;
}

int displayModeFold(const DisplayModeEntry *in, int n, DisplayModeEntry *out,
                    int max) {
    DisplayModeEntry *all;
    int i, kept = 0, count = 0;
    if (in == NULL || out == NULL || n <= 0 || max <= 0) {
        return 0;
    }
    all = (DisplayModeEntry *)malloc(sizeof(DisplayModeEntry) * (size_t)n);
    if (all == NULL) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (in[i].w > 0 && in[i].h > 0) {
            all[count] = in[i];
            if (!(all[count].density > 0.0f)) all[count].density = 1.0f;
            count++;
        }
    }
    qsort(all, (size_t)count, sizeof(DisplayModeEntry), modeOrder);
    for (i = 0; i < count && kept < max; i++) {
        if (kept > 0 && displayModeSame(&out[kept - 1], &all[i])) {
            continue;
        }
        out[kept++] = all[i];
    }
    free(all);
    return kept;
}

int displayModeFind(const DisplayModeEntry *list, int n, int w, int h,
                    float refresh) {
    DisplayModeEntry want;
    int i;
    want.w = w;
    want.h = h;
    want.refresh = refresh;
    want.density = 1.0f;
    for (i = 0; list != NULL && i < n; i++) {
        if (displayModeSame(&list[i], &want)) {
            return i;
        }
    }
    return -1;
}

char *displayModeLabel(const DisplayModeEntry *m, const char *rate,
                       const char *mark, char *buf, size_t bufSize) {
    int key;
    char number[24];
    char rated[96];
    const char *at;
    size_t lead;
    if (buf == NULL || bufSize == 0) {
        return buf;
    }
    buf[0] = '\0';
    if (m == NULL) {
        return buf;
    }
    key = displayModeRefreshKey(m->refresh);
    if (key == 0) {
        snprintf(buf, bufSize, "%d x %d%s", m->w, m->h, mark ? mark : "");
        return buf;
    }
    if (key % 100 == 0) {
        snprintf(number, sizeof(number), "%d", key / 100);
    } else {
        snprintf(number, sizeof(number), "%d.%02d", key / 100, key % 100);
    }
    /* The rate's words around its number, the first {string1} alone. */
    if (rate == NULL) rate = "{string1} Hz";
    at = strstr(rate, "{string1}");
    if (at == NULL) {
        snprintf(rated, sizeof(rated), "%s", rate);
    } else {
        lead = (size_t)(at - rate);
        snprintf(rated, sizeof(rated), "%.*s%s%s", (int)lead, rate, number,
                 at + 9);
    }
    snprintf(buf, bufSize, "%d x %d, %s%s", m->w, m->h, rated, mark ? mark : "");
    return buf;
}

DisplayFullKind displayModeStartKind(const DisplayModePrefs *saved,
                                     bool offered,
                                     const DisplayModeEntry *list, int n) {
    if (saved == NULL || saved->kind != DISPLAY_KIND_RESOLUTION || !offered) {
        return DISPLAY_KIND_DESKTOP;
    }
    if (displayModeFind(list, n, saved->w, saved->h, saved->refresh) < 0) {
        return DISPLAY_KIND_DESKTOP;
    }
    return DISPLAY_KIND_RESOLUTION;
}

DisplayChoice displayChoiceOf(bool fullScreen, DisplayFullKind kind) {
    if (!fullScreen) return DISPLAY_CHOICE_WINDOWED;
    return kind == DISPLAY_KIND_RESOLUTION ? DISPLAY_CHOICE_RESOLUTION
                                           : DISPLAY_CHOICE_DESKTOP;
}

bool displayChoiceNeedsKeep(DisplayChoice to) {
    return to == DISPLAY_CHOICE_RESOLUTION;
}

bool displaySyncedChoiceMovesWindow(bool changed, bool inGame, bool movable,
                                    bool wanted, bool windowFull) {
    return changed && !inGame && movable && wanted != windowFull;
}

/* ---- prefs ---- */

static int readInt(const char *key, int def) {
    char buf[32], defText[32];
    snprintf(defText, sizeof(defText), "%d", def);
    prefsGetString(DISPLAY_MODE_PREFS_SECTION, key, defText, buf, sizeof(buf));
    return atoi(buf);
}

void displayModePrefsRead(DisplayModePrefs *out) {
    char buf[32];
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    prefsGetString(DISPLAY_MODE_PREFS_SECTION, DISPLAY_MODE_KEY_KIND,
                   DISPLAY_MODE_KIND_DESKTOP_WORD, buf, sizeof(buf));
    out->kind = strcmp(buf, DISPLAY_MODE_KIND_RES_WORD) == 0
                    ? DISPLAY_KIND_RESOLUTION
                    : DISPLAY_KIND_DESKTOP;
    out->w = readInt(DISPLAY_MODE_KEY_WIDTH, 0);
    out->h = readInt(DISPLAY_MODE_KEY_HEIGHT, 0);
    prefsGetString(DISPLAY_MODE_PREFS_SECTION, DISPLAY_MODE_KEY_REFRESH, "0",
                   buf, sizeof(buf));
    out->refresh = (float)atof(buf);
    out->displayX = readInt(DISPLAY_MODE_KEY_DISPLAY_X, 0);
    out->displayY = readInt(DISPLAY_MODE_KEY_DISPLAY_Y, 0);
    /* A resolution with no size is not one. */
    if (out->kind == DISPLAY_KIND_RESOLUTION && (out->w <= 0 || out->h <= 0)) {
        out->kind = DISPLAY_KIND_DESKTOP;
    }
}

static void writeInt(const char *key, int value) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", value);
    prefsSetString(DISPLAY_MODE_PREFS_SECTION, key, buf);
}

void displayModePrefsWrite(const DisplayModePrefs *p) {
    char buf[32];
    if (p == NULL) {
        return;
    }
    prefsSetString(DISPLAY_MODE_PREFS_SECTION, DISPLAY_MODE_KEY_KIND,
                   p->kind == DISPLAY_KIND_RESOLUTION
                       ? DISPLAY_MODE_KIND_RES_WORD
                       : DISPLAY_MODE_KIND_DESKTOP_WORD);
    writeInt(DISPLAY_MODE_KEY_WIDTH, p->w);
    writeInt(DISPLAY_MODE_KEY_HEIGHT, p->h);
    snprintf(buf, sizeof(buf), "%.2f", (double)p->refresh);
    prefsSetString(DISPLAY_MODE_PREFS_SECTION, DISPLAY_MODE_KEY_REFRESH, buf);
    writeInt(DISPLAY_MODE_KEY_DISPLAY_X, p->displayX);
    writeInt(DISPLAY_MODE_KEY_DISPLAY_Y, p->displayY);
}

/* ---- the Keep box ---- */

void displayKeepBoxStart(DisplayKeepBox *box, uint64_t nowMs,
                         uint32_t timeoutMs) {
    box->state = DISPLAY_KEEP_WANT_OPEN;
    box->startMs = nowMs;
    box->timeoutMs = timeoutMs;
}

bool displayKeepBoxActive(const DisplayKeepBox *box) {
    return box != NULL && box->state != DISPLAY_KEEP_IDLE;
}

bool displayKeepBoxWantsOpen(const DisplayKeepBox *box) {
    return box != NULL && box->state == DISPLAY_KEEP_WANT_OPEN;
}

int displayKeepBoxSecondsLeft(const DisplayKeepBox *box, uint64_t nowMs) {
    uint64_t gone, left;
    if (!displayKeepBoxActive(box)) {
        return 0;
    }
    gone = nowMs > box->startMs ? nowMs - box->startMs : 0;
    if (gone >= box->timeoutMs) {
        return 0;
    }
    left = box->timeoutMs - gone;
    return (int)((left + 999u) / 1000u);
}

DisplayKeepResult displayKeepBoxStep(DisplayKeepBox *box, uint64_t nowMs,
                                     bool drawn, DisplayKeepInput input) {
    if (!displayKeepBoxActive(box)) {
        return DISPLAY_KEEP_RESULT_NONE;
    }
    if (input == DISPLAY_KEEP_INPUT_KEEP) {
        box->state = DISPLAY_KEEP_IDLE;
        return DISPLAY_KEEP_RESULT_KEEP;
    }
    if (input == DISPLAY_KEEP_INPUT_REVERT) {
        box->state = DISPLAY_KEEP_IDLE;
        return DISPLAY_KEEP_RESULT_REVERT;
    }
    /* Out of time, whether or not the box could be drawn. */
    if (displayKeepBoxSecondsLeft(box, nowMs) == 0) {
        box->state = DISPLAY_KEEP_IDLE;
        return DISPLAY_KEEP_RESULT_REVERT;
    }
    if (box->state == DISPLAY_KEEP_OPEN && !drawn) {
        /* Up last frame, gone now, and no button: closed some other way. */
        box->state = DISPLAY_KEEP_IDLE;
        return DISPLAY_KEEP_RESULT_REVERT;
    }
    if (drawn) {
        box->state = DISPLAY_KEEP_OPEN;
    }
    return DISPLAY_KEEP_RESULT_NONE;
}

void displayKeepBoxSurfaceRebuilt(DisplayKeepBox *box) {
    if (box != NULL && box->state == DISPLAY_KEEP_OPEN) {
        box->state = DISPLAY_KEEP_WANT_OPEN;
    }
}

DisplayKeepResult displayKeepBoxCancel(DisplayKeepBox *box) {
    if (!displayKeepBoxActive(box)) {
        return DISPLAY_KEEP_RESULT_NONE;
    }
    box->state = DISPLAY_KEEP_IDLE;
    return DISPLAY_KEEP_RESULT_REVERT;
}
