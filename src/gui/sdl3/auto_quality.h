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
 *Filename:      auto_quality.h
 *Purpose:
 *  The parts of the check that chooses the 3D view's
 *  quality for the machine ("Choose for me" on the Settings
 *  dialog's 3D tab, and the offer made the first time the
 *  3D view comes up in a game) that need no window: which
 *  level to measure next and which to choose from the
 *  readings, when the first-time offer is made, what the
 *  question asked before every check says, what "Put it back"
 *  restores, and the last check as the preferences keep it.
 *
 *  The check measures at most three levels with short runs
 *  of the benchmark (BENCH3D_CHECK): High first, then Ultra
 *  if High holds the wanted rate or Medium if it does not,
 *  then Low if Medium does not either. It chooses the
 *  highest level that holds, and Low when none does. Custom
 *  is never chosen.
 *
 *  A level holds when 19 frames in 20 of its measured part
 *  were drawn inside the budget: the wanted rate with a fifth
 *  to spare (72 frames a second for 60). The wanted rate
 *  follows the Frame rate setting: the display's refresh
 *  rate, 60 at most and 60 when it is not known, for Match
 *  display and Unlimited; 60 or 30 for those two choices,
 *  never above the display's refresh rate. The slowest twentieth
 *  is left out so a frame or two held up by something else
 *  on the machine does not decide it; the average is not
 *  used, since a level that averages well can still stutter.
 *  A machine between two levels fails the higher one's
 *  budget and so gets the lower.
 *
 *  The runs are made with VSync off. Where the display
 *  still paces the frames (VSync could not be turned off, or
 *  the frames arrive at the display's own interval with
 *  much of each spent waiting in present), the spare fifth
 *  cannot be seen: such a level holds when 19 frames in 20
 *  kept the display's interval.
 *
 *  Plain C, so the unit tests use it as the game does.
 *********************************************************/

#ifndef AUTO_QUALITY_H
#define AUTO_QUALITY_H

#include <stdbool.h>
#include <stddef.h>

#include "view3d_detail.h"  /* View3dQuality */

#ifdef __cplusplus
extern "C" {
#endif

/* The levels, as SCENE3D_PRESET_* and the "3D View Quality" key have them. */
#define AUTO_QUALITY_LOW     0
#define AUTO_QUALITY_MEDIUM  1
#define AUTO_QUALITY_HIGH    2
#define AUTO_QUALITY_ULTRA   3
#define AUTO_QUALITY_LEVELS  4

/* The most frames a second the check wants, the rate taken for a display
 * whose own is not known, and how much faster than the wanted rate a level
 * must be drawn to hold it. */
#define AUTO_QUALITY_RATE_MAX   60
#define AUTO_QUALITY_SPARE      1.2f
/* A display that paces the frames: how far from its interval the middle
 * frame may be and still be taken as paced by it, the least share of a
 * frame spent waiting in present, and how much over the interval a frame
 * may be and still have kept it. */
#define AUTO_QUALITY_PACED_NEAR   0.03f
#define AUTO_QUALITY_PACED_WAIT   0.25f
#define AUTO_QUALITY_PACED_SLACK  1.10f
/* The fewest measured frames a reading is judged from. */
#define AUTO_QUALITY_MIN_FRAMES 8

/* One level's run, from the benchmark. */
typedef struct AutoQualityReading {
  bool  ok;         /* the run gave figures */
  int   frames;     /* measured frames, the warm-up left out */
  float avgFps;     /* frames over the measured time */
  float medianMs;   /* the middle frame's time */
  float slowMs;     /* the time 19 frames in 20 were faster than */
  float waitMs;     /* time a frame spent in present, average */
  bool  vsyncOn;    /* VSync could not be turned off for the run */
} AutoQualityReading;

/* A check under way, and its outcome. */
typedef struct AutoQualityCheck {
  int   refreshHz;                 /* the display's rate; 0 not known */
  int   wantedFps;                 /* what a level must hold */
  bool  measured[AUTO_QUALITY_LEVELS];
  bool  holds[AUTO_QUALITY_LEVELS];
  bool  paced[AUTO_QUALITY_LEVELS];   /* the display paced that run */
  AutoQualityReading reading[AUTO_QUALITY_LEVELS];
  int   runs;                      /* levels measured so far */
} AutoQualityCheck;

/* The rate a level must hold on a display of refreshHz: that rate, 60 at
 * most, and 60 for a rate of 0 or less (not known). */
int autoQualityWantedFps(int refreshHz);

/* The rate a level must hold for the Frame rate setting frameLimit (a
 * FrameLimit, frame_pacing.h) on a display of refreshHz (0 not known):
 * autoQualityWantedFps for Match display, Unlimited and any other value; 60
 * or 30 for those choices, but never above a known refresh rate. */
int autoQualityWantedFpsFor(int refreshHz, int frameLimit);

/* Whether the display paced the reading's frames, and whether the reading
 * holds wantedFps on a display of refreshHz (0 not known). */
bool autoQualityPaced(const AutoQualityReading *r, int refreshHz);
bool autoQualityHolds(const AutoQualityReading *r, int wantedFps,
                      int refreshHz);

/* Starts a check for a display of refreshHz (0 not known). */
void autoQualityBegin(AutoQualityCheck *c, int refreshHz);

/* The level to measure next, or -1 when the readings are enough. */
int autoQualityNext(const AutoQualityCheck *c);

/* The most runs the check can come to from where it stands: the runs made
 * so far and those still to come if every one of them fails. 3 at the
 * start, 2 once High has held, and the runs made once it has ended. The
 * line over the runs says "Run 2 of 3" from this and c->runs + 1. */
int autoQualityRunsMost(const AutoQualityCheck *c);

/* A level's reading. Nothing for a level out of range. */
void autoQualityGive(AutoQualityCheck *c, int level,
                     const AutoQualityReading *r);

/* The outcome, once autoQualityNext is -1. */
typedef struct AutoQualityOutcome {
  bool  ok;        /* false when no level could be drawn at all: nothing is
                      chosen and the quality is left as it was */
  int   level;     /* the level chosen: never Custom */
  bool  holds;     /* false when even Low is under the wanted rate */
  bool  paced;     /* the display paced the chosen level's run */
  int   fps;       /* the chosen level's rate, rounded for showing ("about
                      90"); the display's rate when paced */
  int   wholeFps;  /* the same to the nearest whole frame, for the box that
                      says what was set ("ran High at 118 frames a
                      second"); the display's rate when paced */
  int   wantedFps;
} AutoQualityOutcome;
void autoQualityOutcomeOf(const AutoQualityCheck *c, AutoQualityOutcome *out);

/* A rate rounded for showing after "about": to the nearest 5 from 30 up,
 * to the nearest whole frame under that, and never under 1. */
int autoQualityRoundFps(float fps);

/* When the first-time offer is made. */
typedef enum AutoQualityOffer {
  AUTO_QUALITY_OFFER_NEVER = 0,  /* a quality has been chosen: never ask */
  AUTO_QUALITY_OFFER_LATER,      /* not now; ask when this is asked again */
  AUTO_QUALITY_OFFER_NOW
} AutoQualityOffer;

typedef struct AutoQualityOfferWhen {
  bool qualityChosen;  /* the preferences hold a quality, or one was chosen
                          this session (View3dQuality.chosen) */
  bool view3dShowing;  /* a game is running and drawn by the 3D view */
  bool canPause;       /* the player can pause this game: a single player
                          game, where the check holds nobody else up */
  bool canMeasure;     /* the benchmark's runs can be drawn here */
  bool qualityForced;  /* WINBOLO_SCENE3D_QUALITY decides the quality */
  bool otherBoxUp;     /* another box, panel or message has the player */
} AutoQualityOfferWhen;
AutoQualityOffer autoQualityOfferNow(const AutoQualityOfferWhen *w);

/* The question asked before every check, from the first-time offer or
 * "Choose for me": which of its lines it has, and the quality its No button
 * keeps. */
typedef struct AutoQualityAsk {
  bool pauseLine;   /* asked inside a single player game, which waits */
  bool customLine;  /* Custom is the quality: the check puts a level in its
                       place */
  bool onceLine;    /* the first-time offer: it is not made again */
  int  keepChoice;  /* SCENE3D_PRESET_* or VIEW3D_QUALITY_CUSTOM */
} AutoQualityAsk;
void autoQualityAskOf(bool inGame, bool firstTime, int choice,
                      AutoQualityAsk *out);

/* How a check ended, for the box that says so: a level was set, the player
   stopped it, or no level could be drawn and nothing was set. */
typedef enum AutoQualityEnd {
  AUTO_QUALITY_END_SET = 0,
  AUTO_QUALITY_END_STOPPED,
  AUTO_QUALITY_END_FAILED
} AutoQualityEnd;
AutoQualityEnd autoQualityEndOf(bool stopped, const AutoQualityOutcome *out);

/* The last check, as the preferences keep it under [WINDOW] "3D View
 * Check": "level,fps,width,height,refresh,holds,paced". */
typedef struct AutoQualityLast {
  bool have;       /* a check has been made on this machine */
  int  level;
  int  fps;        /* as AutoQualityOutcome.fps */
  int  width, height;   /* the size it was measured at */
  int  refreshHz;
  bool holds;
  bool paced;
} AutoQualityLast;

/* The key's text for a check, and a check from the key's text: false, with
 * out->have false, for text that is not one (an empty or damaged value). */
#define AUTO_QUALITY_LAST_TEXT 64
void autoQualityLastFormat(const AutoQualityLast *last, char *out, size_t cap);
bool autoQualityLastParse(const char *text, AutoQualityLast *out);

/* Read from and written to the preferences. Nothing is written for a last
 * check that was never made, except that a key already holding one is
 * emptied, which reads back as no check ("Put it back" after the first
 * check on a machine). */
void autoQualityLastRead(AutoQualityLast *out);
void autoQualityLastWrite(const AutoQualityLast *last);

/* What "Put it back", in the box that says what a check set, puts back:
 * the quality and the last check as they were when the check started.
 * Kept when the check starts; applying it gives the quality as it was,
 * Custom and its values included, marked as chosen (the question has been
 * answered, so the first-time offer is not made again), and the last check
 * as it was, none included. */
typedef struct AutoQualityUndo {
  View3dQuality   quality;
  AutoQualityLast last;
} AutoQualityUndo;
void autoQualityUndoKeep(AutoQualityUndo *u, const View3dQuality *q,
                         const AutoQualityLast *last);
void autoQualityUndoApply(const AutoQualityUndo *u, View3dQuality *q,
                          AutoQualityLast *last);

/* The game's own last check, kept by the front end (gamefront.c). */
extern AutoQualityLast gameFrontView3dCheck;

#ifdef __cplusplus
}
#endif

#endif /* AUTO_QUALITY_H */
