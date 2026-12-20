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
 * The game window's full screen kind, the parts with no
 * window (src/gui/sdl3/display_mode.c).
 *
 *   - display_mode_fold:       largest first, the same size
 *                              and rate listed once (lowest
 *                              density kept), sizeless entries
 *                              dropped, the cap kept, finding
 *                              an entry by size and rate
 *   - display_mode_label:      "1920 x 1080, 144 Hz", a
 *                              fractional rate, no rate, the
 *                              desktop's mark
 *   - display_mode_start_kind: the saved resolution only when
 *                              offered and still listed; the
 *                              desktop's own otherwise; the
 *                              dialog's three choices
 *   - display_mode_prefs:      the keys round trip through a
 *                              shut and reloaded file; a file
 *                              without them (from before they
 *                              existed) reads as the desktop's
 *                              own; an unknown kind word, and a
 *                              resolution with no size, too
 *   - display_mode_keep_box:   Keep, Revert, the countdown
 *                              running out, the box closed some
 *                              other way, the box reopened
 *                              after the window's own rebuild,
 *                              cancel, and nothing left set
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "test_harness.h"
#include "gui/sdl3/display_mode.h"

static DisplayModeEntry mode(int w, int h, float refresh, float density) {
    DisplayModeEntry m;
    m.w = w;
    m.h = h;
    m.refresh = refresh;
    m.density = density;
    return m;
}

int run_display_mode_fold(void) {
    DisplayModeEntry in[12];
    DisplayModeEntry out[DISPLAY_MODE_LIST_MAX];
    int n = 0, count;

    /* Out of order, with duplicates from two pixel formats, a scaled
       duplicate, two rates that differ by less than the precision kept, a
       fractional rate, and an entry with no size. */
    in[n++] = mode(1280, 720, 60.0f, 1.0f);
    in[n++] = mode(1920, 1080, 60.0f, 1.0f);
    in[n++] = mode(1920, 1080, 144.0f, 1.0f);
    in[n++] = mode(1920, 1080, 60.0f, 1.0f);     /* other format */
    in[n++] = mode(2560, 1440, 59.951f, 1.0f);
    in[n++] = mode(1920, 1080, 144.0f, 2.0f);    /* same, scaled */
    in[n++] = mode(1920, 1080, 59.94f, 1.0f);
    in[n++] = mode(2560, 1440, 59.949f, 1.0f);   /* within 0.01 Hz */
    in[n++] = mode(0, 0, 60.0f, 1.0f);           /* no size */
    in[n++] = mode(1680, 1050, 60.0f, 1.0f);     /* larger area than 1440x1080 */
    in[n++] = mode(1440, 1080, 60.0f, 1.0f);

    count = displayModeFold(in, n, out, DISPLAY_MODE_LIST_MAX);
    UT_ASSERT_MSG(count == 7, "count %d", count);

    /* Largest area first, highest rate first within a size. */
    UT_ASSERT(out[0].w == 2560 && out[0].h == 1440);
    UT_ASSERT(out[1].w == 1920 && out[1].h == 1080 &&
              displayModeRefreshKey(out[1].refresh) == 14400);
    UT_ASSERT(out[1].density == 1.0f);  /* the unscaled one was kept */
    UT_ASSERT(out[2].w == 1920 && displayModeRefreshKey(out[2].refresh) == 6000);
    UT_ASSERT(out[3].w == 1920 && displayModeRefreshKey(out[3].refresh) == 5994);
    /* 1680x1050 = 1,764,000 > 1440x1080 = 1,555,200. */
    UT_ASSERT(out[4].w == 1680);
    UT_ASSERT(out[5].w == 1440);
    UT_ASSERT(out[6].w == 1280);

    /* Every pair is different. */
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            UT_ASSERT(!displayModeSame(&out[i], &out[j]));
        }
    }

    /* Find by size and rate, the rate to 0.01 Hz. */
    UT_ASSERT(displayModeFind(out, count, 1920, 1080, 144.0f) == 1);
    UT_ASSERT(displayModeFind(out, count, 1920, 1080, 59.94f) == 3);
    UT_ASSERT(displayModeFind(out, count, 2560, 1440, 59.95f) == 0);
    UT_ASSERT(displayModeFind(out, count, 1920, 1080, 120.0f) == -1);
    UT_ASSERT(displayModeFind(out, count, 800, 600, 60.0f) == -1);
    UT_ASSERT(displayModeFind(NULL, 0, 800, 600, 60.0f) == -1);

    /* The cap: only the largest few are kept. */
    count = displayModeFold(in, n, out, 2);
    UT_ASSERT(count == 2);
    UT_ASSERT(out[0].w == 2560 && out[1].w == 1920);

    /* Nothing in, nothing out. */
    UT_ASSERT(displayModeFold(in, 0, out, DISPLAY_MODE_LIST_MAX) == 0);
    UT_ASSERT(displayModeFold(NULL, 3, out, DISPLAY_MODE_LIST_MAX) == 0);
    return 0;
}

int run_display_mode_label(void) {
    char buf[96];
    DisplayModeEntry m = mode(1920, 1080, 144.0f, 1.0f);

    UT_ASSERT(strcmp(displayModeLabel(&m, NULL, NULL, buf, sizeof(buf)),
                     "1920 x 1080, 144 Hz") == 0);
    UT_ASSERT(strcmp(displayModeLabel(&m, NULL, " (desktop)", buf, sizeof(buf)),
                     "1920 x 1080, 144 Hz (desktop)") == 0);
    m.refresh = 59.94f;
    UT_ASSERT(strcmp(displayModeLabel(&m, NULL, NULL, buf, sizeof(buf)),
                     "1920 x 1080, 59.94 Hz") == 0);
    m.refresh = 59.999f;  /* rounds to 60.00 */
    UT_ASSERT(strcmp(displayModeLabel(&m, NULL, NULL, buf, sizeof(buf)),
                     "1920 x 1080, 60 Hz") == 0);
    m.refresh = 0.0f;
    UT_ASSERT(strcmp(displayModeLabel(&m, NULL, NULL, buf, sizeof(buf)),
                     "1920 x 1080") == 0);
    /* The rate written another way, its number where {string1} is. */
    m.refresh = 60.0f;
    UT_ASSERT(strcmp(displayModeLabel(&m, "{string1} Hz (x)", NULL, buf, sizeof(buf)),
                     "1920 x 1080, 60 Hz (x)") == 0);
    UT_ASSERT(strcmp(displayModeLabel(&m, "Hz {string1}", NULL, buf, sizeof(buf)),
                     "1920 x 1080, Hz 60") == 0);
    m.refresh = 0.0f;
    /* Short buffer: cut, still ended. */
    UT_ASSERT(strlen(displayModeLabel(&m, NULL, NULL, buf, 5)) == 4);
    return 0;
}

int run_display_mode_start_kind(void) {
    DisplayModeEntry list[3];
    DisplayModePrefs saved;
    list[0] = mode(2560, 1440, 144.0f, 1.0f);
    list[1] = mode(1920, 1080, 60.0f, 1.0f);
    list[2] = mode(1280, 720, 60.0f, 1.0f);

    memset(&saved, 0, sizeof(saved));
    saved.kind = DISPLAY_KIND_RESOLUTION;
    saved.w = 1920;
    saved.h = 1080;
    saved.refresh = 60.0f;

    /* Still offered and listed: the resolution. */
    UT_ASSERT(displayModeStartKind(&saved, true, list, 3) ==
              DISPLAY_KIND_RESOLUTION);
    /* The monitor no longer has it: the desktop's own. */
    saved.refresh = 75.0f;
    UT_ASSERT(displayModeStartKind(&saved, true, list, 3) == DISPLAY_KIND_DESKTOP);
    saved.refresh = 60.0f;
    saved.w = 1600;
    UT_ASSERT(displayModeStartKind(&saved, true, list, 3) == DISPLAY_KIND_DESKTOP);
    saved.w = 1920;
    /* No modes at all (display gone). */
    UT_ASSERT(displayModeStartKind(&saved, true, NULL, 0) == DISPLAY_KIND_DESKTOP);
    /* Listed, but a resolution cannot be chosen here now. */
    UT_ASSERT(displayModeStartKind(&saved, false, list, 3) == DISPLAY_KIND_DESKTOP);
    /* The desktop's own was saved. */
    saved.kind = DISPLAY_KIND_DESKTOP;
    UT_ASSERT(displayModeStartKind(&saved, true, list, 3) == DISPLAY_KIND_DESKTOP);
    UT_ASSERT(displayModeStartKind(NULL, true, list, 3) == DISPLAY_KIND_DESKTOP);

    /* The dialog's choices. */
    UT_ASSERT(displayChoiceOf(false, DISPLAY_KIND_DESKTOP) == DISPLAY_CHOICE_WINDOWED);
    UT_ASSERT(displayChoiceOf(false, DISPLAY_KIND_RESOLUTION) == DISPLAY_CHOICE_WINDOWED);
    UT_ASSERT(displayChoiceOf(true, DISPLAY_KIND_DESKTOP) == DISPLAY_CHOICE_DESKTOP);
    UT_ASSERT(displayChoiceOf(true, DISPLAY_KIND_RESOLUTION) == DISPLAY_CHOICE_RESOLUTION);
    /* Only a resolution is asked about. */
    UT_ASSERT(displayChoiceNeedsKeep(DISPLAY_CHOICE_RESOLUTION));
    UT_ASSERT(!displayChoiceNeedsKeep(DISPLAY_CHOICE_DESKTOP));
    UT_ASSERT(!displayChoiceNeedsKeep(DISPLAY_CHOICE_WINDOWED));
    return 0;
}

#if defined(_WIN32)

/* The prefs document is file-backed and the scratch path is POSIX here, as
   in test_prefs_roundtrip.c. */
int run_display_mode_prefs(void) { return 0; }

#else

#include <unistd.h>

#include "common/prefs.h"

static void cleanup(const char *path) {
    char sibling[1100];
    unlink(path);
    snprintf(sibling, sizeof(sibling), "%s.tmp", path);
    unlink(sibling);
    snprintf(sibling, sizeof(sibling), "%s.corrupt", path);
    unlink(sibling);
}

int run_display_mode_prefs(void) {
    char path[1024];
    char buf[64];
    DisplayModePrefs p, back;

    UT_ASSERT(utScratchPath(path, sizeof(path), "display_mode_prefs.json"));

    /* A file from before the keys: the window's other keys and the full
       screen flag, and nothing else. It reads as the desktop's own. */
    cleanup(path);
    prefsInit(path);
    UT_ASSERT(prefsSetString("WINDOW", "Window X", "100"));
    UT_ASSERT(prefsSetString("WINDOW", "Window Y", "80"));
    UT_ASSERT(prefsSetString("MENU", "Show Full Screen Map", "Yes"));
    prefsShutdown();
    prefsInit(path);
    displayModePrefsRead(&back);
    UT_ASSERT(back.kind == DISPLAY_KIND_DESKTOP);
    UT_ASSERT(back.w == 0 && back.h == 0 && back.refresh == 0.0f);
    UT_ASSERT(back.displayX == 0 && back.displayY == 0);
    /* Reading wrote nothing, and the flag is untouched. */
    prefsGetString("WINDOW", DISPLAY_MODE_KEY_KIND, "<unset>", buf, sizeof(buf));
    UT_ASSERT(strcmp(buf, "<unset>") == 0);
    prefsGetString("MENU", "Show Full Screen Map", "<unset>", buf, sizeof(buf));
    UT_ASSERT(strcmp(buf, "Yes") == 0);
    prefsShutdown();

    /* A resolution on a display left of the main one, round trip through a
       shut and reloaded file. */
    cleanup(path);
    prefsInit(path);
    memset(&p, 0, sizeof(p));
    p.kind = DISPLAY_KIND_RESOLUTION;
    p.w = 2560;
    p.h = 1440;
    p.refresh = 59.95f;
    p.displayX = -2560;
    p.displayY = 0;
    displayModePrefsWrite(&p);
    prefsShutdown();
    prefsInit(path);
    displayModePrefsRead(&back);
    UT_ASSERT(back.kind == DISPLAY_KIND_RESOLUTION);
    UT_ASSERT(back.w == 2560 && back.h == 1440);
    UT_ASSERT(displayModeRefreshKey(back.refresh) == 5995);
    UT_ASSERT(back.displayX == -2560 && back.displayY == 0);
    /* The words in the file are the ones documented. */
    prefsGetString("WINDOW", DISPLAY_MODE_KEY_KIND, "", buf, sizeof(buf));
    UT_ASSERT(strcmp(buf, "Resolution") == 0);
    prefsGetString("WINDOW", DISPLAY_MODE_KEY_REFRESH, "", buf, sizeof(buf));
    UT_ASSERT(strcmp(buf, "59.95") == 0);

    /* The desktop's own, keeping the last resolution for next time. */
    p.kind = DISPLAY_KIND_DESKTOP;
    displayModePrefsWrite(&p);
    prefsShutdown();
    prefsInit(path);
    displayModePrefsRead(&back);
    UT_ASSERT(back.kind == DISPLAY_KIND_DESKTOP);
    UT_ASSERT(back.w == 2560 && back.h == 1440);
    prefsGetString("WINDOW", DISPLAY_MODE_KEY_KIND, "", buf, sizeof(buf));
    UT_ASSERT(strcmp(buf, "Desktop") == 0);

    /* A word it does not know, and a resolution with no size. */
    UT_ASSERT(prefsSetString("WINDOW", DISPLAY_MODE_KEY_KIND, "Exclusive"));
    displayModePrefsRead(&back);
    UT_ASSERT(back.kind == DISPLAY_KIND_DESKTOP);
    UT_ASSERT(prefsSetString("WINDOW", DISPLAY_MODE_KEY_KIND, "Resolution"));
    UT_ASSERT(prefsSetString("WINDOW", DISPLAY_MODE_KEY_WIDTH, "0"));
    displayModePrefsRead(&back);
    UT_ASSERT(back.kind == DISPLAY_KIND_DESKTOP);

    prefsShutdown();
    cleanup(path);
    return 0;
}

#endif /* !_WIN32 */

int run_display_mode_keep_box(void) {
    DisplayKeepBox box;
    memset(&box, 0, sizeof(box));
    const uint32_t t = DISPLAY_KEEP_TIMEOUT_MS;

    UT_ASSERT(t == 15000u);

    /* Idle: nothing happens, nothing to draw. */
    UT_ASSERT(!displayKeepBoxActive(&box));
    UT_ASSERT(displayKeepBoxStep(&box, 0, false, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(displayKeepBoxSecondsLeft(&box, 0) == 0);
    UT_ASSERT(displayKeepBoxCancel(&box) == DISPLAY_KEEP_RESULT_NONE);

    /* Keep. */
    displayKeepBoxStart(&box, 1000, t);
    UT_ASSERT(displayKeepBoxActive(&box) && displayKeepBoxWantsOpen(&box));
    UT_ASSERT(displayKeepBoxSecondsLeft(&box, 1000) == 15);
    UT_ASSERT(displayKeepBoxStep(&box, 1016, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(box.state == DISPLAY_KEEP_OPEN);
    UT_ASSERT(displayKeepBoxSecondsLeft(&box, 1001) == 15);
    UT_ASSERT(displayKeepBoxSecondsLeft(&box, 2000) == 14);
    UT_ASSERT(displayKeepBoxSecondsLeft(&box, 15999) == 1);
    UT_ASSERT(displayKeepBoxStep(&box, 5000, true, DISPLAY_KEEP_INPUT_KEEP) ==
              DISPLAY_KEEP_RESULT_KEEP);
    UT_ASSERT(!displayKeepBoxActive(&box));
    /* Left idle: a later frame does nothing. */
    UT_ASSERT(displayKeepBoxStep(&box, 99999, false, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);

    /* Revert (the button, Escape or pad B). */
    displayKeepBoxStart(&box, 0, t);
    UT_ASSERT(displayKeepBoxStep(&box, 16, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(displayKeepBoxStep(&box, 32, true, DISPLAY_KEEP_INPUT_REVERT) ==
              DISPLAY_KEEP_RESULT_REVERT);
    UT_ASSERT(!displayKeepBoxActive(&box));

    /* The countdown runs out with the box up: revert, at 15 s and not
       before. */
    displayKeepBoxStart(&box, 0, t);
    UT_ASSERT(displayKeepBoxStep(&box, 16, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(displayKeepBoxStep(&box, 14999, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(displayKeepBoxStep(&box, 15000, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_REVERT);
    UT_ASSERT(!displayKeepBoxActive(&box));

    /* The countdown runs out with the box never drawn (another box above
       it the whole time): still revert. */
    displayKeepBoxStart(&box, 0, t);
    UT_ASSERT(displayKeepBoxStep(&box, 16, false, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(displayKeepBoxWantsOpen(&box));
    UT_ASSERT(displayKeepBoxStep(&box, 20000, false, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_REVERT);
    UT_ASSERT(!displayKeepBoxActive(&box));

    /* Drawn, then not drawn with no button: closed some other way (another
       box in its place). That is a revert, and nothing stays set. */
    displayKeepBoxStart(&box, 0, t);
    UT_ASSERT(displayKeepBoxStep(&box, 16, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(displayKeepBoxStep(&box, 32, false, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_REVERT);
    UT_ASSERT(!displayKeepBoxActive(&box));
    UT_ASSERT(box.state == DISPLAY_KEEP_IDLE);
    /* Started again, it is a fresh box with the whole time. */
    displayKeepBoxStart(&box, 40000, t);
    UT_ASSERT(displayKeepBoxSecondsLeft(&box, 40000) == 15);
    UT_ASSERT(displayKeepBoxStep(&box, 40016, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);

    /* The window rebuilt its ImGui context for this box's own change: the
       box opens again, and the missed frame is not a close. */
    displayKeepBoxSurfaceRebuilt(&box);
    UT_ASSERT(displayKeepBoxWantsOpen(&box));
    UT_ASSERT(displayKeepBoxStep(&box, 40050, false, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(displayKeepBoxStep(&box, 40066, true, DISPLAY_KEEP_INPUT_NONE) ==
              DISPLAY_KEEP_RESULT_NONE);
    UT_ASSERT(box.state == DISPLAY_KEEP_OPEN);
    /* The rebuild does not restart the countdown. */
    UT_ASSERT(displayKeepBoxSecondsLeft(&box, 54000) == 1);

    /* The Settings window closing, or the mode changing under the box. */
    UT_ASSERT(displayKeepBoxCancel(&box) == DISPLAY_KEEP_RESULT_REVERT);
    UT_ASSERT(!displayKeepBoxActive(&box));
    UT_ASSERT(displayKeepBoxCancel(&box) == DISPLAY_KEEP_RESULT_NONE);

    /* A rebuild with no box up leaves it idle. */
    displayKeepBoxSurfaceRebuilt(&box);
    UT_ASSERT(!displayKeepBoxActive(&box));
    return 0;
}

int run_display_mode_synced_choice(void) {
    /* The saved choice differs from the window, both ways round. */
    UT_ASSERT(displaySyncedChoiceMovesWindow(true, false, true, false, true));
    UT_ASSERT(displaySyncedChoiceMovesWindow(true, false, true, true, false));
    /* The window is as the choice says already. */
    UT_ASSERT(!displaySyncedChoiceMovesWindow(true, false, true, true, true));
    UT_ASSERT(!displaySyncedChoiceMovesWindow(true, false, true, false, false));
    /* The download left the choice alone. */
    UT_ASSERT(!displaySyncedChoiceMovesWindow(false, false, true, false, true));
    UT_ASSERT(!displaySyncedChoiceMovesWindow(false, false, true, true, false));
    /* Never in a game, nor where the window always fills the screen. */
    UT_ASSERT(!displaySyncedChoiceMovesWindow(true, true, true, false, true));
    UT_ASSERT(!displaySyncedChoiceMovesWindow(true, true, true, true, false));
    UT_ASSERT(!displaySyncedChoiceMovesWindow(true, false, false, false, true));
    UT_ASSERT(!displaySyncedChoiceMovesWindow(true, false, false, true, false));
    return 0;
}
