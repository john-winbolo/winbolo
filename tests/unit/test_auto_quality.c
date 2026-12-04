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
 *Name:          Automatic 3D Quality tests
 *Filename:      test_auto_quality.c
 *Purpose:
 *  The automatic 3D quality check's rules
 *  (gui/sdl3/auto_quality.h), over readings made up here:
 *   - bench3d_check_length:      the check's run length, the
 *     warm-up's frames left out, and the time 19 frames in
 *     20 are faster than.
 *   - auto_quality_choice:       a fast machine gets Ultra,
 *     one between two levels the lower, one that averages
 *     well but stutters the lower, a hopeless one Low and
 *     is told so, and no check measures more than three
 *     levels.
 *   - auto_quality_paced:        readings paced by the
 *     display.
 *   - auto_quality_never_custom: every pattern of levels
 *     holding or not chooses one of the four levels.
 *   - auto_quality_never_saved:  a quality never saved told
 *     from a saved default, through the preferences.
 *   - auto_quality_offer:        the first offer: once only,
 *     and put off in a game that cannot be paused.
 *   - auto_quality_last:         the last check's text and
 *     its keeping in the preferences.
 *   - auto_quality_ask:          the question asked before a
 *     check (its lines and the quality No keeps), how a
 *     check ended, and the "Run 2 of 3" count.
 *   - auto_quality_put_back:     Put it back restores the
 *     quality, Custom's values and the last check as they
 *     were, through the preferences too.
 *   - auto_quality_wanted_by_frame_rate: the rate aimed at
 *     follows the Frame rate setting.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "test_harness.h"
#include "gui/sdl3/auto_quality.h"
#include "gui/sdl3/bench3d.h"
#include "gui/sdl3/view3d_detail.h"
#include "client_frontend/frame_pacing.h"

#ifndef _WIN32
#include <unistd.h>
#include "common/prefs.h"
#endif

static bool nearTo(float a, float b, float within) {
  return fabsf(a - b) <= within;
}

/* A reading of count frames that all took ms, with wait of each spent in
   present. */
static AutoQualityReading steady(float ms, int count, float wait) {
  AutoQualityReading r;
  memset(&r, 0, sizeof r);
  r.ok = true;
  r.frames = count;
  r.avgFps = 1000.0f / ms;
  r.medianMs = ms;
  r.slowMs = ms;
  r.waitMs = wait;
  return r;
}

/* A reading from frame times, as the benchmark makes one. */
static AutoQualityReading readingOf(const float *ms, int count) {
  AutoQualityReading r;
  Bench3dStats st;
  memset(&r, 0, sizeof r);
  if (!bench3dStatsFrom(ms, count, &st)) return r;
  r.ok = true;
  r.frames = st.frames;
  r.avgFps = st.avgFps;
  r.medianMs = st.medianMs;
  r.slowMs = st.slowMs;
  return r;
}

/* Runs a whole check on a machine that draws each level's frames in the
   given time; -1 for a level that gives no figures. Returns the outcome and
   how many levels were measured, and which. */
static AutoQualityOutcome checkOf(const float msOfLevel[AUTO_QUALITY_LEVELS],
                                  int refreshHz, int *runs, bool *measured) {
  AutoQualityCheck c;
  AutoQualityOutcome out;
  autoQualityBegin(&c, refreshHz);
  for (int guard = 0; guard < 8; guard++) {
    int level = autoQualityNext(&c);
    if (level < 0) break;
    AutoQualityReading r;
    memset(&r, 0, sizeof r);
    if (msOfLevel[level] > 0.0f) r = steady(msOfLevel[level], 200, 0.1f);
    autoQualityGive(&c, level, &r);
  }
  autoQualityOutcomeOf(&c, &out);
  if (runs != NULL) *runs = c.runs;
  if (measured != NULL) {
    memcpy(measured, c.measured, sizeof c.measured);
  }
  return out;
}

int run_bench3d_check_length(void) {
  /* The check's run: a warm-up and a short measured part, three seconds in
     all, so three levels and their getting ready come to about ten. */
  UT_ASSERT(bench3dWarmupSeconds(BENCH3D_CHECK) > 0.5f);
  UT_ASSERT(nearTo(bench3dWarmupSeconds(BENCH3D_CHECK) +
                   bench3dMeasureSeconds(BENCH3D_CHECK), 3.0f, 0.001f));
  /* Quick and Full are as they were. */
  UT_ASSERT(nearTo(bench3dWarmupSeconds(BENCH3D_QUICK), 1.5f, 0.001f));
  UT_ASSERT(nearTo(bench3dMeasureSeconds(BENCH3D_QUICK), 8.0f, 0.001f));
  UT_ASSERT(nearTo(bench3dWarmupSeconds(BENCH3D_FULL), 3.0f, 0.001f));
  UT_ASSERT(nearTo(bench3dMeasureSeconds(BENCH3D_FULL), 20.0f, 0.001f));

  /* Frames in the warm-up are not counted. */
  UT_ASSERT(!bench3dFrameCounts(0.0f, BENCH3D_CHECK));
  UT_ASSERT(!bench3dFrameCounts(0.74f, BENCH3D_CHECK));
  UT_ASSERT(bench3dFrameCounts(0.75f, BENCH3D_CHECK));
  UT_ASSERT(!bench3dFrameCounts(1.4f, BENCH3D_QUICK));
  UT_ASSERT(bench3dFrameCounts(1.5f, BENCH3D_QUICK));

  /* A run whose first frames are slow, the view still making what it draws
     with, then steady at 8 ms: only the counted frames make the reading,
     which holds 60 as if the slow ones had never been. */
  float counted[512];
  int n = 0;
  float t = 0.0f;
  float length = bench3dWarmupSeconds(BENCH3D_CHECK) +
                 bench3dMeasureSeconds(BENCH3D_CHECK);
  while (t < length && n < 512) {
    float ms = t < 0.6f ? 150.0f : 8.0f;
    if (bench3dFrameCounts(t, BENCH3D_CHECK)) counted[n++] = ms;
    t += ms / 1000.0f;
  }
  UT_ASSERT(n > 200);
  AutoQualityReading r = readingOf(counted, n);
  UT_ASSERT(r.ok && nearTo(r.slowMs, 8.0f, 0.001f));
  UT_ASSERT(autoQualityHolds(&r, 60, 60));

  /* The time 19 frames in 20 are faster than: of 100 frames, the 95th. */
  float ms[100];
  for (int i = 0; i < 100; i++) ms[i] = (float)(100 - i);  /* 100 .. 1 */
  Bench3dStats st;
  UT_ASSERT(bench3dStatsFrom(ms, 100, &st));
  UT_ASSERT(nearTo(st.slowMs, 95.0f, 0.001f));
  /* Of 20, the 19th; of one, itself. */
  UT_ASSERT(bench3dStatsFrom(ms, 20, &st));    /* 100 .. 81 */
  UT_ASSERT(nearTo(st.slowMs, 99.0f, 0.001f));
  UT_ASSERT(bench3dStatsFrom(ms, 1, &st));
  UT_ASSERT(nearTo(st.slowMs, 100.0f, 0.001f));
  /* Three slow frames in a hundred do not move it; six do. */
  for (int i = 0; i < 100; i++) ms[i] = i < 3 ? 80.0f : 10.0f;
  UT_ASSERT(bench3dStatsFrom(ms, 100, &st));
  UT_ASSERT(nearTo(st.slowMs, 10.0f, 0.001f));
  for (int i = 0; i < 100; i++) ms[i] = i < 6 ? 80.0f : 10.0f;
  UT_ASSERT(bench3dStatsFrom(ms, 100, &st));
  UT_ASSERT(nearTo(st.slowMs, 80.0f, 0.001f));
  return 0;
}

int run_auto_quality_choice(void) {
  int runs = 0;
  bool measured[AUTO_QUALITY_LEVELS];

  /* The wanted rate: the display's, 60 at most, 60 when not known. */
  UT_ASSERT(autoQualityWantedFps(60) == 60);
  UT_ASSERT(autoQualityWantedFps(144) == 60);
  UT_ASSERT(autoQualityWantedFps(50) == 50);
  UT_ASSERT(autoQualityWantedFps(0) == 60);
  UT_ASSERT(autoQualityWantedFps(-3) == 60);

  /* A fast machine: Ultra, from two levels measured (High, then Ultra). */
  const float fast[4] = { 1.0f, 2.0f, 3.0f, 5.0f };
  AutoQualityOutcome out = checkOf(fast, 60, &runs, measured);
  UT_ASSERT(out.ok && out.holds && out.level == AUTO_QUALITY_ULTRA);
  UT_ASSERT(runs == 2 && measured[AUTO_QUALITY_HIGH] &&
            measured[AUTO_QUALITY_ULTRA] && !measured[AUTO_QUALITY_LOW] &&
            !measured[AUTO_QUALITY_MEDIUM]);
  UT_ASSERT(out.fps == 200 && out.wantedFps == 60);

  /* Between two levels: Ultra at 66 frames a second is over 60 but has not
     the fifth to spare (72), so the lower level, High, is chosen. */
  const float between[4] = { 3.0f, 5.0f, 8.0f, 15.0f };
  out = checkOf(between, 60, &runs, NULL);
  UT_ASSERT(out.ok && out.holds && out.level == AUTO_QUALITY_HIGH);
  UT_ASSERT(runs == 2 && out.fps == 125);
  /* Just inside the spare (13.8 ms is 72.5 a second) it is Ultra. */
  const float inside[4] = { 3.0f, 5.0f, 8.0f, 13.8f };
  out = checkOf(inside, 60, &runs, NULL);
  UT_ASSERT(out.level == AUTO_QUALITY_ULTRA);
  /* And just outside (14.0 ms is 71.4), High. */
  const float outside[4] = { 3.0f, 5.0f, 8.0f, 14.0f };
  out = checkOf(outside, 60, &runs, NULL);
  UT_ASSERT(out.level == AUTO_QUALITY_HIGH);

  /* High does not hold, Medium does: Medium, from two levels. */
  const float middling[4] = { 6.0f, 11.0f, 18.0f, 30.0f };
  out = checkOf(middling, 60, &runs, measured);
  UT_ASSERT(out.ok && out.holds && out.level == AUTO_QUALITY_MEDIUM);
  UT_ASSERT(runs == 2 && !measured[AUTO_QUALITY_ULTRA] &&
            !measured[AUTO_QUALITY_LOW]);

  /* Only Low holds: three levels measured. */
  const float slow[4] = { 12.0f, 20.0f, 30.0f, 50.0f };
  out = checkOf(slow, 60, &runs, measured);
  UT_ASSERT(out.ok && out.holds && out.level == AUTO_QUALITY_LOW);
  UT_ASSERT(runs == 3 && !measured[AUTO_QUALITY_ULTRA]);

  /* A hopeless machine (the software renderer here): Low, and the outcome
     says it does not hold, with the rate it does make. */
  const float hopeless[4] = { 55.0f, 70.0f, 90.0f, 140.0f };
  out = checkOf(hopeless, 60, &runs, NULL);
  UT_ASSERT(out.ok && !out.holds && out.level == AUTO_QUALITY_LOW);
  UT_ASSERT(runs == 3 && out.fps == 18 && out.wantedFps == 60);

  /* A display slower than 60 asks for its own rate: 50 with the spare is
     60, which 16 ms a frame holds and 17 does not. */
  const float pal[4] = { 4.0f, 8.0f, 16.0f, 17.0f };
  out = checkOf(pal, 50, &runs, NULL);
  UT_ASSERT(out.level == AUTO_QUALITY_HIGH && out.wantedFps == 50);
  /* A 144 Hz display asks for 60, not 144. */
  out = checkOf(between, 144, &runs, NULL);
  UT_ASSERT(out.level == AUTO_QUALITY_HIGH && out.wantedFps == 60);

  /* A level that averages well but stutters does not hold: 90 frames in
     100 at 5 ms and ten at 40 ms average 118 a second, and one frame in
     ten is far over the budget. */
  float stutter[100];
  for (int i = 0; i < 100; i++) stutter[i] = i % 10 == 0 ? 40.0f : 5.0f;
  AutoQualityReading r = readingOf(stutter, 100);
  UT_ASSERT(r.ok && r.avgFps > 100.0f);
  UT_ASSERT(!autoQualityHolds(&r, 60, 60));
  /* Two stray frames in a hundred do not fail it. */
  for (int i = 0; i < 100; i++) stutter[i] = i == 20 || i == 70 ? 90.0f : 5.0f;
  r = readingOf(stutter, 100);
  UT_ASSERT(autoQualityHolds(&r, 60, 60));
  /* In a whole check: High stutters, Medium is smooth. */
  {
    AutoQualityCheck c;
    autoQualityBegin(&c, 60);
    UT_ASSERT(autoQualityNext(&c) == AUTO_QUALITY_HIGH);
    for (int i = 0; i < 100; i++) stutter[i] = i % 10 == 0 ? 40.0f : 5.0f;
    r = readingOf(stutter, 100);
    autoQualityGive(&c, AUTO_QUALITY_HIGH, &r);
    UT_ASSERT(autoQualityNext(&c) == AUTO_QUALITY_MEDIUM);
    r = steady(4.0f, 300, 0.1f);
    autoQualityGive(&c, AUTO_QUALITY_MEDIUM, &r);
    UT_ASSERT(autoQualityNext(&c) == -1);
    autoQualityOutcomeOf(&c, &out);
    UT_ASSERT(out.ok && out.level == AUTO_QUALITY_MEDIUM && out.fps == 250);
  }

  /* Too few frames to judge from do not hold. */
  r = steady(5.0f, AUTO_QUALITY_MIN_FRAMES - 1, 0.1f);
  UT_ASSERT(!autoQualityHolds(&r, 60, 60));
  r = steady(5.0f, AUTO_QUALITY_MIN_FRAMES, 0.1f);
  UT_ASSERT(autoQualityHolds(&r, 60, 60));
  UT_ASSERT(!autoQualityHolds(NULL, 60, 60));

  /* A level whose run gave no figures counts as not holding; the levels
     under it are still tried. */
  const float noHigh[4] = { 3.0f, 5.0f, -1.0f, 9.0f };
  out = checkOf(noHigh, 60, &runs, NULL);
  UT_ASSERT(out.ok && out.holds && out.level == AUTO_QUALITY_MEDIUM);
  /* Nothing could be drawn at all: no choice is made. */
  const float nothing[4] = { -1.0f, -1.0f, -1.0f, -1.0f };
  out = checkOf(nothing, 60, &runs, NULL);
  UT_ASSERT(!out.ok && runs == 3);
  /* Drawn at High, too slow, and the lower levels gave no figures: Low
     all the same, not held. */
  const float onlyHigh[4] = { -1.0f, -1.0f, 40.0f, -1.0f };
  out = checkOf(onlyHigh, 60, &runs, NULL);
  UT_ASSERT(out.ok && !out.holds && out.level == AUTO_QUALITY_LOW);

  /* The rate as shown after "about". */
  UT_ASSERT(autoQualityRoundFps(91.7f) == 90);
  UT_ASSERT(autoQualityRoundFps(92.6f) == 95);
  UT_ASSERT(autoQualityRoundFps(30.0f) == 30);
  UT_ASSERT(autoQualityRoundFps(29.4f) == 29);
  UT_ASSERT(autoQualityRoundFps(13.5f) == 14);
  UT_ASSERT(autoQualityRoundFps(0.2f) == 1);
  UT_ASSERT(autoQualityRoundFps(-5.0f) == 1);
  return 0;
}

int run_auto_quality_paced(void) {
  /* VSync could not be turned off on a 60 Hz display: every level that
     keeps up reads 16.7 ms. Without the spare to see, a level holds when
     its frames kept the display's interval. */
  AutoQualityReading r = steady(16.67f, 135, 12.0f);
  r.vsyncOn = true;
  UT_ASSERT(autoQualityPaced(&r, 60));
  UT_ASSERT(autoQualityHolds(&r, 60, 60));
  /* The same reading with VSync off and no waiting is a machine that only
     just makes 60: no spare, so it does not hold. */
  AutoQualityReading bare = steady(16.67f, 135, 0.2f);
  UT_ASSERT(!autoQualityPaced(&bare, 60));
  UT_ASSERT(!autoQualityHolds(&bare, 60, 60));

  /* Paced, and missing every other refresh (33 ms): it does not hold. */
  r = steady(33.3f, 70, 20.0f);
  r.vsyncOn = true;
  UT_ASSERT(!autoQualityHolds(&r, 60, 60));
  /* Paced with one frame in ten missing a refresh: it does not hold. */
  r = steady(16.67f, 135, 12.0f);
  r.vsyncOn = true;
  r.slowMs = 33.3f;
  UT_ASSERT(!autoQualityHolds(&r, 60, 60));

  /* VSync reported off, but the frames arrive at the display's interval
     with most of each spent waiting in present: taken as paced. */
  r = steady(16.7f, 135, 13.0f);
  UT_ASSERT(autoQualityPaced(&r, 60));
  UT_ASSERT(autoQualityHolds(&r, 60, 60));
  /* Away from the interval it is not, whatever the wait. */
  r = steady(15.0f, 150, 13.0f);
  UT_ASSERT(!autoQualityPaced(&r, 60));
  UT_ASSERT(!autoQualityHolds(&r, 60, 60));
  /* A display whose rate is not known paces nothing unless VSync says. */
  r = steady(16.7f, 135, 13.0f);
  UT_ASSERT(!autoQualityPaced(&r, 0));

  /* A 30 Hz display paces at 33 ms: the wanted rate is 30, and it holds. */
  r = steady(33.3f, 70, 25.0f);
  r.vsyncOn = true;
  UT_ASSERT(autoQualityHolds(&r, autoQualityWantedFps(30), 30));

  /* A whole check on a machine paced at 60 that keeps up at every level:
     Ultra, said as the display's rate. */
  AutoQualityCheck c;
  AutoQualityOutcome out;
  autoQualityBegin(&c, 60);
  for (int guard = 0; guard < 8; guard++) {
    int level = autoQualityNext(&c);
    if (level < 0) break;
    r = steady(16.67f, 135, 12.0f);
    r.vsyncOn = true;
    autoQualityGive(&c, level, &r);
  }
  autoQualityOutcomeOf(&c, &out);
  UT_ASSERT(out.ok && out.holds && out.paced &&
            out.level == AUTO_QUALITY_ULTRA && out.fps == 60 && c.runs == 2);

  /* Paced at 60, High drops to half rate and Medium keeps up: Medium. */
  autoQualityBegin(&c, 60);
  for (int guard = 0; guard < 8; guard++) {
    int level = autoQualityNext(&c);
    if (level < 0) break;
    r = level >= AUTO_QUALITY_HIGH ? steady(33.3f, 70, 20.0f)
                                   : steady(16.67f, 135, 12.0f);
    r.vsyncOn = true;
    autoQualityGive(&c, level, &r);
  }
  autoQualityOutcomeOf(&c, &out);
  UT_ASSERT(out.ok && out.holds && out.level == AUTO_QUALITY_MEDIUM);
  return 0;
}

int run_auto_quality_never_custom(void) {
  /* Every pattern of the four levels holding, not holding or giving no
     figures (three to the fourth of them): the choice is one of the four
     levels, never Custom (4), from at most three levels measured, and it is
     a level that held whenever one that was measured did. */
  for (int pattern = 0; pattern < 81; pattern++) {
    float ms[AUTO_QUALITY_LEVELS];
    int p = pattern;
    for (int i = 0; i < AUTO_QUALITY_LEVELS; i++) {
      int kind = p % 3;
      p /= 3;
      ms[i] = kind == 0 ? 5.0f : kind == 1 ? 40.0f : -1.0f;
    }
    int runs = 0;
    bool measured[AUTO_QUALITY_LEVELS];
    AutoQualityOutcome out = checkOf(ms, 60, &runs, measured);
    UT_ASSERT(runs >= 2 && runs <= 3);
    UT_ASSERT(measured[AUTO_QUALITY_HIGH]);
    if (!out.ok) {
      /* Only when nothing measured gave figures. */
      for (int i = 0; i < AUTO_QUALITY_LEVELS; i++) {
        UT_ASSERT(!measured[i] || ms[i] < 0.0f);
      }
      continue;
    }
    UT_ASSERT(out.level >= AUTO_QUALITY_LOW && out.level <= AUTO_QUALITY_ULTRA);
    UT_ASSERT(out.level != VIEW3D_QUALITY_CUSTOM);
    bool anyHeld = false;
    for (int i = 0; i < AUTO_QUALITY_LEVELS; i++) {
      if (measured[i] && ms[i] == 5.0f) anyHeld = true;
    }
    UT_ASSERT(out.holds == anyHeld);
    if (out.holds) {
      UT_ASSERT(measured[out.level] && ms[out.level] == 5.0f);
    } else {
      UT_ASSERT(out.level == AUTO_QUALITY_LOW);
    }
  }
  /* A level out of range is not taken. */
  AutoQualityCheck c;
  AutoQualityReading r = steady(1.0f, 500, 0.0f);
  autoQualityBegin(&c, 60);
  autoQualityGive(&c, VIEW3D_QUALITY_CUSTOM, &r);
  autoQualityGive(&c, -1, &r);
  UT_ASSERT(c.runs == 0 && autoQualityNext(&c) == AUTO_QUALITY_HIGH);
  return 0;
}

int run_auto_quality_offer(void) {
  AutoQualityOfferWhen w;
  memset(&w, 0, sizeof w);
  /* A new player's first 3D game, single player, nothing else up. */
  w.qualityChosen = false;
  w.view3dShowing = true;
  w.canPause = true;
  w.canMeasure = true;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_NOW);

  /* In a network game (the player cannot pause it) it is put off, and is
     due again in the next game that can be paused. */
  w.canPause = false;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_LATER);
  w.canPause = true;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_NOW);

  /* Not while the classic view is showing, another box is up, the 3D view
     cannot be measured, or the quality is forced. */
  w.view3dShowing = false;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_LATER);
  w.view3dShowing = true;
  w.otherBoxUp = true;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_LATER);
  w.otherBoxUp = false;
  w.canMeasure = false;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_LATER);
  w.canMeasure = true;
  w.qualityForced = true;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_LATER);
  w.qualityForced = false;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_NOW);

  /* Once only: answered either way the quality is a chosen one, and it is
     never due again, whatever else is so. */
  View3dQuality q;
  view3dQualityDefaults(&q);
  UT_ASSERT(!q.chosen);
  q.chosen = true;                      /* "Not now" */
  w.qualityChosen = q.chosen;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_NEVER);
  view3dQualityDefaults(&q);
  view3dQualityPick(&q, AUTO_QUALITY_HIGH);   /* the check's choice */
  UT_ASSERT(q.chosen && q.choice == AUTO_QUALITY_HIGH);
  w.qualityChosen = q.chosen;
  w.canPause = false;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_NEVER);
  UT_ASSERT(autoQualityOfferNow(NULL) == AUTO_QUALITY_OFFER_NEVER);
  return 0;
}

int run_auto_quality_ask(void) {
  AutoQualityAsk ask;

  /* From Settings on the menu, at Medium: only the lines every question
     has, and No keeps Medium. */
  autoQualityAskOf(false, false, SCENE3D_PRESET_MEDIUM, &ask);
  UT_ASSERT(!ask.pauseLine && !ask.customLine && !ask.onceLine);
  UT_ASSERT(ask.keepChoice == SCENE3D_PRESET_MEDIUM);
  /* From Settings inside a single player game, at High: the game waits. */
  autoQualityAskOf(true, false, SCENE3D_PRESET_HIGH, &ask);
  UT_ASSERT(ask.pauseLine && !ask.customLine && !ask.onceLine);
  UT_ASSERT(ask.keepChoice == SCENE3D_PRESET_HIGH);
  /* Over Custom: the line that says a level will take its place, and No
     keeps Custom. */
  autoQualityAskOf(false, false, VIEW3D_QUALITY_CUSTOM, &ask);
  UT_ASSERT(ask.customLine && ask.keepChoice == VIEW3D_QUALITY_CUSTOM);
  autoQualityAskOf(true, false, VIEW3D_QUALITY_CUSTOM, &ask);
  UT_ASSERT(ask.pauseLine && ask.customLine);
  /* The first-time offer: in a game, with the line that it is not asked
     again. */
  autoQualityAskOf(true, true, SCENE3D_PRESET_MEDIUM, &ask);
  UT_ASSERT(ask.pauseLine && ask.onceLine && !ask.customLine);
  /* A choice out of range is taken as Medium. */
  autoQualityAskOf(false, false, 9, &ask);
  UT_ASSERT(ask.keepChoice == SCENE3D_PRESET_MEDIUM && !ask.customLine);
  autoQualityAskOf(false, false, -1, &ask);
  UT_ASSERT(ask.keepChoice == SCENE3D_PRESET_MEDIUM);

  /* How a check ended. */
  AutoQualityOutcome out;
  memset(&out, 0, sizeof out);
  UT_ASSERT(autoQualityEndOf(false, &out) == AUTO_QUALITY_END_FAILED);
  UT_ASSERT(autoQualityEndOf(false, NULL) == AUTO_QUALITY_END_FAILED);
  out.ok = true;
  UT_ASSERT(autoQualityEndOf(false, &out) == AUTO_QUALITY_END_SET);
  /* Stopped is stopped, whatever the readings so far came to. */
  UT_ASSERT(autoQualityEndOf(true, &out) == AUTO_QUALITY_END_STOPPED);
  UT_ASSERT(autoQualityEndOf(true, NULL) == AUTO_QUALITY_END_STOPPED);

  /* The box's rate is the whole figure, not the "about" one; the
     display's when paced. */
  {
    const float between[4] = { 3.0f, 5.0f, 8.47f, 15.0f };
    out = checkOf(between, 60, NULL, NULL);
    UT_ASSERT(out.level == AUTO_QUALITY_HIGH);
    UT_ASSERT(out.wholeFps == 118 && out.fps == 120);
  }

  /* "Run 2 of 3": the most runs there can be, from where the check
     stands. */
  AutoQualityCheck c;
  AutoQualityReading held = steady(5.0f, 200, 0.1f);
  AutoQualityReading failed = steady(40.0f, 50, 0.1f);
  UT_ASSERT(autoQualityRunsMost(NULL) == 0);
  autoQualityBegin(&c, 60);
  UT_ASSERT(c.runs + 1 == 1 && autoQualityRunsMost(&c) == 3);
  /* High holds: Ultra is the last, so run 2 of 2. */
  autoQualityGive(&c, AUTO_QUALITY_HIGH, &held);
  UT_ASSERT(c.runs + 1 == 2 && autoQualityRunsMost(&c) == 2);
  autoQualityGive(&c, AUTO_QUALITY_ULTRA, &failed);
  UT_ASSERT(autoQualityNext(&c) == -1 && autoQualityRunsMost(&c) == 2);
  /* High fails: run 2 of 3, Medium; Medium holds and it ends at 2. */
  autoQualityBegin(&c, 60);
  autoQualityGive(&c, AUTO_QUALITY_HIGH, &failed);
  UT_ASSERT(c.runs + 1 == 2 && autoQualityRunsMost(&c) == 3);
  autoQualityGive(&c, AUTO_QUALITY_MEDIUM, &held);
  UT_ASSERT(autoQualityNext(&c) == -1 && autoQualityRunsMost(&c) == 2);
  /* High and Medium fail: run 3 of 3, Low. */
  autoQualityBegin(&c, 60);
  autoQualityGive(&c, AUTO_QUALITY_HIGH, &failed);
  autoQualityGive(&c, AUTO_QUALITY_MEDIUM, &failed);
  UT_ASSERT(c.runs + 1 == 3 && autoQualityRunsMost(&c) == 3);
  /* Never more than three, in every pattern. */
  for (int pattern = 0; pattern < 81; pattern++) {
    float ms[AUTO_QUALITY_LEVELS];
    int p = pattern;
    for (int i = 0; i < AUTO_QUALITY_LEVELS; i++) {
      int kind = p % 3;
      p /= 3;
      ms[i] = kind == 0 ? 5.0f : kind == 1 ? 40.0f : -1.0f;
    }
    autoQualityBegin(&c, 60);
    for (int guard = 0; guard < 8; guard++) {
      int level = autoQualityNext(&c);
      if (level < 0) break;
      UT_ASSERT(c.runs + 1 <= autoQualityRunsMost(&c));
      UT_ASSERT(autoQualityRunsMost(&c) <= 3);
      AutoQualityReading r;
      memset(&r, 0, sizeof r);
      if (ms[level] > 0.0f) r = steady(ms[level], 200, 0.1f);
      autoQualityGive(&c, level, &r);
    }
    UT_ASSERT(autoQualityRunsMost(&c) == c.runs);
  }
  return 0;
}

int run_auto_quality_wanted_by_frame_rate(void) {
  /* Match display and Unlimited: the display's rate, 60 at most, 60 when
     not known, as autoQualityWantedFps. */
  static const int kRefresh[] = { 0, 24, 30, 50, 60, 75, 120, 144, 240 };
  for (size_t i = 0; i < sizeof kRefresh / sizeof kRefresh[0]; i++) {
    int hz = kRefresh[i];
    UT_ASSERT(autoQualityWantedFpsFor(hz, FRAME_LIMIT_DISPLAY) ==
              autoQualityWantedFps(hz));
    UT_ASSERT(autoQualityWantedFpsFor(hz, FRAME_LIMIT_UNLIMITED) ==
              autoQualityWantedFps(hz));
    /* A value that is not a choice is taken as Match display. */
    UT_ASSERT(autoQualityWantedFpsFor(hz, 17) == autoQualityWantedFps(hz));
    UT_ASSERT(autoQualityWantedFpsFor(hz, -1) == autoQualityWantedFps(hz));
  }
  UT_ASSERT(autoQualityWantedFpsFor(120, FRAME_LIMIT_DISPLAY) == 60);

  /* 30: 30 on any display that reaches it, and never above the display's
     own rate. */
  UT_ASSERT(autoQualityWantedFpsFor(120, FRAME_LIMIT_30) == 30);
  UT_ASSERT(autoQualityWantedFpsFor(60, FRAME_LIMIT_30) == 30);
  UT_ASSERT(autoQualityWantedFpsFor(30, FRAME_LIMIT_30) == 30);
  UT_ASSERT(autoQualityWantedFpsFor(24, FRAME_LIMIT_30) == 24);
  UT_ASSERT(autoQualityWantedFpsFor(0, FRAME_LIMIT_30) == 30);
  /* 60: 60, never above the display's own rate. */
  UT_ASSERT(autoQualityWantedFpsFor(144, FRAME_LIMIT_60) == 60);
  UT_ASSERT(autoQualityWantedFpsFor(60, FRAME_LIMIT_60) == 60);
  UT_ASSERT(autoQualityWantedFpsFor(50, FRAME_LIMIT_60) == 50);
  UT_ASSERT(autoQualityWantedFpsFor(0, FRAME_LIMIT_60) == 60);

  /* In a whole check on a 120 Hz display: a machine that draws High and
     Medium at 40 frames a second (25 ms) and Low at 50 (20 ms) is given Low,
     not held, aiming at 60; aiming at 30 (36 with the spare, 27.8 ms) it is
     given High. */
  const float machine[4] = { 20.0f, 25.0f, 25.0f, 50.0f };
  AutoQualityOutcome out = checkOf(machine, 120, NULL, NULL);
  UT_ASSERT(out.ok && out.wantedFps == 60 && out.level == AUTO_QUALITY_LOW &&
            !out.holds);
  {
    AutoQualityCheck c;
    autoQualityBegin(&c, 120);
    c.wantedFps = autoQualityWantedFpsFor(120, FRAME_LIMIT_30);
    for (int guard = 0; guard < 8; guard++) {
      int level = autoQualityNext(&c);
      if (level < 0) break;
      AutoQualityReading r = steady(machine[level], 200, 0.1f);
      autoQualityGive(&c, level, &r);
    }
    autoQualityOutcomeOf(&c, &out);
    UT_ASSERT(out.ok && out.holds && out.wantedFps == 30 &&
              out.level == AUTO_QUALITY_HIGH);
  }
  return 0;
}

#ifdef _WIN32

int run_auto_quality_never_saved(void) { return 0; }
int run_auto_quality_last(void) { return 0; }
int run_auto_quality_put_back(void) { return 0; }

#else

static void cleanup(const char *path) {
  char sibling[1100];
  unlink(path);
  snprintf(sibling, sizeof sibling, "%s.tmp", path);
  unlink(sibling);
  snprintf(sibling, sizeof sibling, "%s.corrupt", path);
  unlink(sibling);
}

int run_auto_quality_never_saved(void) {
  char path[1024];
  char buff[64];
  View3dQuality q;
  UT_ASSERT(utScratchPath(path, sizeof path, "prefs.json"));
  cleanup(path);

  /* A new player: no key. Medium, never chosen, and saving the preferences
     writes no key, however often. */
  prefsInit(path);
  view3dQualityRead(&q);
  UT_ASSERT(!q.chosen && q.choice == SCENE3D_PRESET_MEDIUM);
  view3dQualityWrite(&q);
  view3dQualityWrite(&q);
  prefsGetString("WINDOW", "3D View Quality", "", buff, sizeof buff);
  UT_ASSERT(buff[0] == '\0');
  prefsShutdown();
  prefsInit(path);
  view3dQualityRead(&q);
  UT_ASSERT(!q.chosen && q.choice == SCENE3D_PRESET_MEDIUM);

  /* "Not now": the default becomes a chosen one and is written. */
  q.chosen = true;
  view3dQualityWrite(&q);
  prefsGetString("WINDOW", "3D View Quality", "", buff, sizeof buff);
  UT_ASSERT(strcmp(buff, "1") == 0);
  prefsShutdown();
  prefsInit(path);
  view3dQualityRead(&q);
  UT_ASSERT(q.chosen && q.choice == SCENE3D_PRESET_MEDIUM);
  prefsShutdown();
  cleanup(path);

  /* An existing player whose file holds the default, Medium, as every file
     written before this did: chosen, so never asked. */
  prefsInit(path);
  UT_ASSERT(prefsSetString("WINDOW", "3D View Quality", "1"));
  prefsShutdown();
  prefsInit(path);
  view3dQualityRead(&q);
  UT_ASSERT(q.chosen && q.choice == SCENE3D_PRESET_MEDIUM);
  prefsShutdown();
  cleanup(path);

  /* Existing players on any other value, Custom and a damaged one
     included. */
  static const struct { const char *text; int choice; } kHeld[] = {
    { "0", SCENE3D_PRESET_LOW },   { "2", SCENE3D_PRESET_HIGH },
    { "3", SCENE3D_PRESET_ULTRA }, { "4", VIEW3D_QUALITY_CUSTOM },
    { "7", SCENE3D_PRESET_MEDIUM },
  };
  for (size_t i = 0; i < sizeof kHeld / sizeof kHeld[0]; i++) {
    prefsInit(path);
    UT_ASSERT(prefsSetString("WINDOW", "3D View Quality", kHeld[i].text));
    prefsShutdown();
    prefsInit(path);
    view3dQualityRead(&q);
    UT_ASSERT(q.chosen && q.choice == kHeld[i].choice);
    prefsShutdown();
    cleanup(path);
  }

  /* A new player who picks a quality in Settings, or for whom the check
     picks one: chosen and written. */
  prefsInit(path);
  view3dQualityRead(&q);
  UT_ASSERT(!q.chosen);
  view3dQualityPick(&q, SCENE3D_PRESET_ULTRA);
  UT_ASSERT(q.chosen);
  view3dQualityWrite(&q);
  prefsShutdown();
  prefsInit(path);
  view3dQualityRead(&q);
  UT_ASSERT(q.chosen && q.choice == SCENE3D_PRESET_ULTRA);
  prefsShutdown();
  cleanup(path);
  return 0;
}

int run_auto_quality_last(void) {
  AutoQualityLast last, back;
  char text[AUTO_QUALITY_LAST_TEXT];

  memset(&last, 0, sizeof last);
  /* No check: no text. */
  autoQualityLastFormat(&last, text, sizeof text);
  UT_ASSERT(text[0] == '\0');
  UT_ASSERT(!autoQualityLastParse("", &back) && !back.have);
  UT_ASSERT(!autoQualityLastParse(NULL, &back) && !back.have);

  last.have = true;
  last.level = AUTO_QUALITY_HIGH;
  last.fps = 90;
  last.width = 1920;
  last.height = 1080;
  last.refreshHz = 144;
  last.holds = true;
  last.paced = false;
  autoQualityLastFormat(&last, text, sizeof text);
  UT_ASSERT(strcmp(text, "2,90,1920,1080,144,1,0") == 0);
  UT_ASSERT(autoQualityLastParse(text, &back));
  UT_ASSERT(back.have && back.level == AUTO_QUALITY_HIGH && back.fps == 90 &&
            back.width == 1920 && back.height == 1080 &&
            back.refreshHz == 144 && back.holds && !back.paced);

  /* Damaged values are no check: Custom or beyond as the level, too few or
     too many fields, no size. */
  UT_ASSERT(!autoQualityLastParse("4,90,1920,1080,60,1,0", &back) && !back.have);
  UT_ASSERT(!autoQualityLastParse("-1,90,1920,1080,60,1,0", &back));
  UT_ASSERT(!autoQualityLastParse("2,90,1920,1080", &back));
  UT_ASSERT(!autoQualityLastParse("2,90,1920,1080,60,1,0,9", &back));
  UT_ASSERT(!autoQualityLastParse("2,90,0,0,60,1,0", &back));
  UT_ASSERT(!autoQualityLastParse("high", &back));

  /* Through the preferences: nothing kept before a check, then the check. */
  char path[1024];
  UT_ASSERT(utScratchPath(path, sizeof path, "prefs.json"));
  cleanup(path);
  prefsInit(path);
  autoQualityLastRead(&back);
  UT_ASSERT(!back.have);
  memset(&back, 0, sizeof back);
  autoQualityLastWrite(&back);        /* never made: not written */
  prefsGetString("WINDOW", "3D View Check", "", text, sizeof text);
  UT_ASSERT(text[0] == '\0');
  last.level = AUTO_QUALITY_LOW;
  last.fps = 14;
  last.width = 1280;
  last.height = 800;
  last.refreshHz = 60;
  last.holds = false;
  autoQualityLastWrite(&last);
  prefsShutdown();
  prefsInit(path);
  autoQualityLastRead(&back);
  UT_ASSERT(back.have && back.level == AUTO_QUALITY_LOW && back.fps == 14 &&
            back.width == 1280 && back.height == 800 && !back.holds);
  prefsShutdown();
  cleanup(path);
  return 0;
}

int run_auto_quality_put_back(void) {
  char path[1024];
  char buff[AUTO_QUALITY_LAST_TEXT];
  View3dQuality q, back;
  AutoQualityLast last, lastBack;
  AutoQualityUndo undo;
  UT_ASSERT(utScratchPath(path, sizeof path, "prefs.json"));
  cleanup(path);

  /* A player on Custom with values of their own and an earlier check. */
  prefsInit(path);
  view3dQualityDefaults(&q);
  view3dQualityPick(&q, SCENE3D_PRESET_ULTRA);
  view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
  /* A value of their own, one away from Ultra's. */
  const int which = SCENE3D_DETAIL_SAMPLES + 1;
  int ultraLevel = scene3dDetailLevel(&q.custom, which);
  int lastValue = ultraLevel == 0 ? scene3dDetailLevels(which) - 1 : 0;
  UT_ASSERT(lastValue != ultraLevel);
  view3dQualitySetCustom(&q, which, lastValue);
  memset(&last, 0, sizeof last);
  last.have = true;
  last.level = AUTO_QUALITY_MEDIUM;
  last.fps = 75;
  last.width = 1280;
  last.height = 800;
  last.refreshHz = 60;
  last.holds = true;
  view3dQualityWrite(&q);
  autoQualityLastWrite(&last);
  const View3dQuality before = q;

  /* The check starts, keeps what is there, and sets High with a new last
     check, written. */
  autoQualityUndoKeep(&undo, &q, &last);
  view3dQualityPick(&q, AUTO_QUALITY_HIGH);
  last.level = AUTO_QUALITY_HIGH;
  last.fps = 90;
  view3dQualityWrite(&q);
  autoQualityLastWrite(&last);
  prefsGetString("WINDOW", "3D View Quality", "", buff, sizeof buff);
  UT_ASSERT(strcmp(buff, "2") == 0);

  /* Put it back: Custom with its values, and the earlier check. */
  autoQualityUndoApply(&undo, &q, &last);
  UT_ASSERT(q.choice == VIEW3D_QUALITY_CUSTOM && q.chosen && q.customSet);
  UT_ASSERT(memcmp(&q.custom, &before.custom, sizeof q.custom) == 0);
  UT_ASSERT(scene3dDetailLevel(&q.custom, which) == lastValue);
  UT_ASSERT(last.have && last.level == AUTO_QUALITY_MEDIUM && last.fps == 75);
  view3dQualityWrite(&q);
  autoQualityLastWrite(&last);
  prefsShutdown();
  /* And so in the file. */
  prefsInit(path);
  view3dQualityRead(&back);
  autoQualityLastRead(&lastBack);
  UT_ASSERT(back.chosen && back.choice == VIEW3D_QUALITY_CUSTOM);
  UT_ASSERT(scene3dDetailLevel(&back.custom, which) == lastValue);
  UT_ASSERT(lastBack.have && lastBack.level == AUTO_QUALITY_MEDIUM &&
            lastBack.fps == 75 && lastBack.width == 1280);
  prefsShutdown();
  cleanup(path);

  /* A new player's first check, from the offer: never chosen, no check
     kept. Put it back gives Medium, now chosen so the offer is not made
     again, and empties the last check's key. */
  prefsInit(path);
  view3dQualityRead(&q);
  autoQualityLastRead(&last);
  UT_ASSERT(!q.chosen && !last.have);
  autoQualityUndoKeep(&undo, &q, &last);
  view3dQualityPick(&q, AUTO_QUALITY_ULTRA);
  memset(&last, 0, sizeof last);
  last.have = true;
  last.level = AUTO_QUALITY_ULTRA;
  last.fps = 140;
  last.width = 1920;
  last.height = 1080;
  view3dQualityWrite(&q);
  autoQualityLastWrite(&last);
  prefsGetString("WINDOW", "3D View Check", "", buff, sizeof buff);
  UT_ASSERT(buff[0] != '\0');
  autoQualityUndoApply(&undo, &q, &last);
  UT_ASSERT(q.chosen && q.choice == SCENE3D_PRESET_MEDIUM && !last.have);
  view3dQualityWrite(&q);
  autoQualityLastWrite(&last);
  prefsGetString("WINDOW", "3D View Check", "", buff, sizeof buff);
  UT_ASSERT(buff[0] == '\0');
  prefsShutdown();
  prefsInit(path);
  view3dQualityRead(&back);
  autoQualityLastRead(&lastBack);
  UT_ASSERT(back.chosen && back.choice == SCENE3D_PRESET_MEDIUM);
  UT_ASSERT(!lastBack.have);
  AutoQualityOfferWhen w;
  memset(&w, 0, sizeof w);
  w.qualityChosen = back.chosen;
  w.view3dShowing = w.canPause = w.canMeasure = true;
  UT_ASSERT(autoQualityOfferNow(&w) == AUTO_QUALITY_OFFER_NEVER);
  prefsShutdown();
  cleanup(path);

  /* Nothing to keep from or put into: no change. */
  autoQualityUndoKeep(NULL, &q, &last);
  autoQualityUndoApply(NULL, &q, &last);
  autoQualityUndoKeep(&undo, NULL, NULL);
  UT_ASSERT(undo.quality.choice == SCENE3D_PRESET_MEDIUM && !undo.last.have);
  return 0;
}

#endif
