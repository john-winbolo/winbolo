/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Pause record
 *Filename:      pause_record.h
 *Purpose:
 *  The payloads of the log_Pause and log_Resume records in a
 *  round log (.wbv) and in the spectator stream: one when a
 *  pause of the bots or of the whole game begins, and one
 *  when it ends, with how long it lasted in wall time.
 *
 *  log_Pause:  [target 1] [who 1] [reason 1]
 *  log_Resume: [target 1] [who 1] [reason 1] [lengthMs 4]
 *
 *  target is PAUSE_RECORD_TARGET_*, the values of
 *  SimPauseTarget (server_sim.h). who is a player slot or a
 *  SIM_PAUSE_WHO_* value, and reason a SimPauseReason, both
 *  from pause_state.h. lengthMs is big-endian. The layout is
 *  in docs/replay-format.md.
 *
 *  Header only, with no includes but the C library's, so the
 *  server, the viewer (C and C++) and the unit tests use the
 *  same code.
 *********************************************************/

#ifndef PAUSE_RECORD_H
#define PAUSE_RECORD_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* The bytes of each payload. A reader takes a payload at least this long and
   leaves the bytes after these alone. */
#define PAUSE_RECORD_BYTES  3
#define RESUME_RECORD_BYTES 7

/* What was paused: the values of SimPauseTarget. */
#define PAUSE_RECORD_TARGET_BOTS 0u
#define PAUSE_RECORD_TARGET_GAME 1u

/* One record. lengthMs is for log_Resume only, and 0 in a log_Pause. */
typedef struct {
  uint8_t  target;   /* PAUSE_RECORD_TARGET_* */
  uint8_t  who;      /* a player slot or SIM_PAUSE_WHO_* */
  uint8_t  reason;   /* SimPauseReason */
  uint32_t lengthMs; /* the wall time the pause lasted */
} PauseRecord;

/* A length in ms held to what the record carries. */
static inline uint32_t pauseRecordLengthMs(uint64_t ms) {
  return ms > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t) ms;
}

/* Write rec as a log_Pause payload into out, which holds cap bytes. Returns
   the bytes written, or 0 when cap is too small. */
static inline int pauseRecordEncodePause(const PauseRecord *rec, uint8_t *out, int cap) {
  if (rec == NULL || out == NULL || cap < PAUSE_RECORD_BYTES) {
    return 0;
  }
  out[0] = rec->target;
  out[1] = rec->who;
  out[2] = rec->reason;
  return PAUSE_RECORD_BYTES;
}

/* Write rec as a log_Resume payload into out, which holds cap bytes. Returns
   the bytes written, or 0 when cap is too small. */
static inline int pauseRecordEncodeResume(const PauseRecord *rec, uint8_t *out, int cap) {
  if (rec == NULL || out == NULL || cap < RESUME_RECORD_BYTES) {
    return 0;
  }
  out[0] = rec->target;
  out[1] = rec->who;
  out[2] = rec->reason;
  out[3] = (uint8_t) ((rec->lengthMs >> 24) & 0xFFu);
  out[4] = (uint8_t) ((rec->lengthMs >> 16) & 0xFFu);
  out[5] = (uint8_t) ((rec->lengthMs >> 8) & 0xFFu);
  out[6] = (uint8_t) (rec->lengthMs & 0xFFu);
  return RESUME_RECORD_BYTES;
}

/* Read a log_Pause payload of len bytes into rec. FALSE when it is shorter
   than PAUSE_RECORD_BYTES. lengthMs reads 0. */
static inline bool pauseRecordDecodePause(const uint8_t *in, int len, PauseRecord *rec) {
  if (rec == NULL) {
    return false;
  }
  memset(rec, 0, sizeof(*rec));
  if (in == NULL || len < PAUSE_RECORD_BYTES) {
    return false;
  }
  rec->target = in[0];
  rec->who    = in[1];
  rec->reason = in[2];
  return true;
}

/* Read a log_Resume payload of len bytes into rec. FALSE when it is shorter
   than RESUME_RECORD_BYTES. */
static inline bool pauseRecordDecodeResume(const uint8_t *in, int len, PauseRecord *rec) {
  if (rec == NULL) {
    return false;
  }
  memset(rec, 0, sizeof(*rec));
  if (in == NULL || len < RESUME_RECORD_BYTES) {
    return false;
  }
  rec->target   = in[0];
  rec->who      = in[1];
  rec->reason   = in[2];
  rec->lengthMs = ((uint32_t) in[3] << 24) | ((uint32_t) in[4] << 16) |
                  ((uint32_t) in[5] << 8) | (uint32_t) in[6];
  return true;
}

#endif /* PAUSE_RECORD_H */
