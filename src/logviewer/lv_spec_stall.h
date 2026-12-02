/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_spec_stall.h - when a live spectator feed has stalled, and what the wait
 * for the seed shows
 *
 * The spectator host (spectatorRun in logviewer.c) shows "connection lost"
 * when nothing has arrived for a while. A game the server has paused records
 * no ticks, so no record and no new countdown value can arrive while it is
 * paused; the server sends the pause state again every 2 seconds instead,
 * and the host counts a new one (the event count specDrainServerPause
 * reads) as something arrived.
 *
 * Header-only, with no ImGui and no decoder, so the unit tests can check both
 * choices.
 */

#ifndef LV_SPEC_STALL_H
#define LV_SPEC_STALL_H

#include <stdbool.h>
#include <stdint.h>

#include "../gui/lang.h"     /* langid, STR_LV_SPEC_*, langPauseNoteLines,
                              * SIM_PAUSE_FLAG_* via pause_state.h */

/* Whether the spectator feed has stalled. progress: something arrived
 * from the server this pass (a record, a new countdown value, or a pause
 * state, which the server repeats every 2 seconds while the game is
 * paused and nothing else can arrive). Returns true when limitMs have
 * passed with none. */
static inline bool lvSpecFeedStalled(uint32_t nowMs, uint32_t *lastProgressMs,
                                     bool progress, uint32_t limitMs) {
  if (progress) {
    *lastProgressMs = nowMs;
    return false;
  }
  return (uint32_t)(nowMs - *lastProgressMs) > limitMs;
}

/* What the centre of the screen shows while the spectator waits for its
 * seed. */
typedef enum {
  LV_SPEC_WAIT_CONNECTING = 0,  /* nothing heard yet */
  LV_SPEC_WAIT_COUNTDOWN,       /* "spectating begins in N" */
  LV_SPEC_WAIT_PAUSED,          /* the server's game pause line */
  LV_SPEC_WAIT_LOST             /* "connection lost" */
} LvSpecWaitKind;

/* The centre message of the wait for the seed. A lost connection comes
 * first, then a countdown value the server has sent. With no countdown and
 * the game paused, the message is the game line of the pause note ("Waiting
 * for a player" while the server waits for a human player, else "Game
 * paused"): a server waiting at tick 0 has no recorded tick, so it sends no
 * countdown. Otherwise "connecting". *outId is the lang id to show; for
 * LV_SPEC_WAIT_COUNTDOWN it is STR_LV_SPEC_BEGINS_IN_FMT, and the caller
 * formats the value. */
static inline LvSpecWaitKind lvSpecWaitChoose(bool connectionLost,
                                              bool haveCountdown,
                                              uint8_t pauseFlags,
                                              uint8_t pauseReason,
                                              langid *outId) {
  langid lines[2];
  if (connectionLost) {
    *outId = (langid)STR_LV_SPEC_CONNECTION_LOST;
    return LV_SPEC_WAIT_LOST;
  }
  if (haveCountdown) {
    *outId = (langid)STR_LV_SPEC_BEGINS_IN_FMT;
    return LV_SPEC_WAIT_COUNTDOWN;
  }
  if ((pauseFlags & SIM_PAUSE_FLAG_GAME) != 0 &&
      langPauseNoteLines((uint8_t)(pauseFlags & SIM_PAUSE_FLAG_GAME),
                         pauseReason, lines) > 0) {
    *outId = lines[0];
    return LV_SPEC_WAIT_PAUSED;
  }
  *outId = (langid)STR_LV_SPEC_CONNECTING;
  return LV_SPEC_WAIT_CONNECTING;
}

#endif /* LV_SPEC_STALL_H */
