/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_pause_line.h - the events panel line for a log_Pause or log_Resume record
 *
 * Which translated line a pause or a resume gets, and the arguments it is
 * filled with: who did it, from the player's name the caller looked up, and
 * for a resume how long the pause lasted. A target, who or reason the viewer
 * does not know gets the plain "Game paused" or "Game resumed after 1:32"
 * line, never an empty one.
 *
 * Header-only, with no ImGui and no decoder, so the unit tests can check the
 * choice and the length text.
 */

#ifndef LV_PAUSE_LINE_H
#define LV_PAUSE_LINE_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../gui/lang.h"     /* STR_LV_PAUSE_*, STR_LV_RESUME_*, MessageArgs */
#include "pause_state.h"     /* SIM_PAUSE_REASON_*, SIM_PAUSE_WHO_* */
#include "pause_record.h"    /* PauseRecord, PAUSE_RECORD_TARGET_* */

/* A pause's length as minutes and seconds, "1:32", with the hours in front
   from one hour on, "1:02:07". The seconds are cut, not rounded. Returns the
   characters written, as snprintf does. */
static inline int lvPauseFormatLength(uint32_t ms, char *dest, size_t size) {
  uint32_t secs = ms / 1000u;
  uint32_t h = secs / 3600u;
  uint32_t m = (secs / 60u) % 60u;
  uint32_t s = secs % 60u;

  if (dest == NULL || size == 0) return 0;
  if (h > 0) {
    return snprintf(dest, size, "%u:%02u:%02u", (unsigned)h, (unsigned)m, (unsigned)s);
  }
  return snprintf(dest, size, "%u:%02u", (unsigned)m, (unsigned)s);
}

/* Whether who is a player slot rather than a SIM_PAUSE_WHO_* value. */
static inline bool lvPauseWhoIsSlot(uint8_t who) {
  return who < MAX_TANKS;
}

/* The line for rec, a log_Resume when resume is true, else a log_Pause.
   whoName is the name of the player in slot rec->who; it is read only when
   that is a slot, and may be NULL or empty otherwise. args is cleared and filled:
   playerName with whoName, string1 with the length of a resume. Returns the
   lang id of the line. */
static inline langid lvPauseLineChoose(const PauseRecord *rec, bool resume,
                                       const char *whoName, MessageArgs *args) {
  bool game;
  bool bySlot;

  memset(args, 0, sizeof(*args));
  if (resume) {
    lvPauseFormatLength(rec->lengthMs, args->string1, sizeof(args->string1));
  }
  /* A target the viewer does not know is named as the game. */
  game = rec->target != PAUSE_RECORD_TARGET_BOTS;
  /* A slot the viewer has no name for gets the plain line. */
  bySlot = lvPauseWhoIsSlot(rec->who) && whoName != NULL && whoName[0] != '\0';
  if (bySlot) {
    snprintf(args->playerName, sizeof(args->playerName), "%.*s",
             (int)sizeof(args->playerName) - 1, whoName);
  }

  if (rec->reason == SIM_PAUSE_REASON_MANUAL &&
      (rec->target == PAUSE_RECORD_TARGET_BOTS ||
       rec->target == PAUSE_RECORD_TARGET_GAME)) {
    if (bySlot) {
      if (resume) return game ? STR_LV_RESUME_GAME_BY : STR_LV_RESUME_AI_BY;
      return game ? STR_LV_PAUSE_GAME_BY : STR_LV_PAUSE_AI_BY;
    }
    if (rec->who == SIM_PAUSE_WHO_CONSOLE) {
      if (resume) return game ? STR_LV_RESUME_GAME_CONSOLE : STR_LV_RESUME_AI_CONSOLE;
      return game ? STR_LV_PAUSE_GAME_CONSOLE : STR_LV_PAUSE_AI_CONSOLE;
    }
  } else if (rec->target == PAUSE_RECORD_TARGET_GAME) {
    if (rec->reason == SIM_PAUSE_REASON_NO_HUMANS) {
      return resume ? STR_LV_RESUME_GAME_NO_HUMANS : STR_LV_PAUSE_GAME_NO_HUMANS;
    }
    if (rec->reason == SIM_PAUSE_REASON_SINGLE_PLAYER) {
      return resume ? STR_LV_RESUME_GAME_SOLO : STR_LV_PAUSE_GAME_SOLO;
    }
    /* A player's own pause: who is the pauser on a pause, and on a resume
       the player or the console that ended it, or nobody when its game
       ended during it. The two ends nobody chose name why. */
    if (rec->reason == SIM_PAUSE_REASON_PLAYER) {
      if (bySlot) return resume ? STR_LV_RESUME_GAME_BY : STR_LV_PAUSE_GAME_BY;
      if (resume && rec->who == SIM_PAUSE_WHO_CONSOLE) return STR_LV_RESUME_GAME_CONSOLE;
    }
    if (resume && rec->reason == SIM_PAUSE_REASON_TIME_LIMIT) {
      return STR_LV_RESUME_GAME_TIME_LIMIT;
    }
    if (resume && rec->reason == SIM_PAUSE_REASON_PAUSER_LEFT) {
      return STR_LV_RESUME_GAME_PAUSER_LEFT;
    }
  }
  if (resume) return game ? STR_LV_RESUME_GAME : STR_LV_RESUME_AI;
  return game ? STR_LV_PAUSE_GAME : STR_LV_PAUSE_AI;
}

#endif /* LV_PAUSE_LINE_H */
