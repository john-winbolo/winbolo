/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 */

/*********************************************************
 *Name:          Command-stream parser
 *Filename:      cmd_stdin.h
 *Purpose:
 *  JSON-per-line command stream for scripted scenario
 *  drivers in WinBoloHeadless (--cmd-stdin) and
 *  WinBoloDS (-cmd-stdin). Lines have shape
 *
 *    {"tick": 100, "op": "add_bot"}
 *    {"tick": 110, "op": "set_team", "slot": 0, "team": 1}
 *    {"tick": 130, "op": "alliance_request", "from": 0, "to": 1}
 *    {"tick": 150, "op": "name_change", "slot": 0, "name": "Alpha"}
 *
 *  The parser is intentionally hand-rolled (flat objects,
 *  no nested objects/arrays) so neither binary picks up a
 *  JSON-library dependency on the test path. Comment lines
 *  starting with '#' and blank lines are skipped. Malformed
 *  lines abort the binary with exit code 2.
 *
 *  Tick-based dispatch is the caller's job: cmdStdinPeek
 *  exposes the next pending command, cmdStdinConsume
 *  advances when the caller's tick has reached the queued
 *  command's tick.
 *********************************************************/

#ifndef CMD_STDIN_H
#define CMD_STDIN_H

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "global.h"
#include "wire_limits.h"

typedef enum {
  CMD_OP_ADD_BOT,
  CMD_OP_SET_TEAM,
  CMD_OP_SET_READY,
  CMD_OP_NAME_CHANGE,
  CMD_OP_ALLIANCE_REQUEST,
  CMD_OP_ALLIANCE_ACCEPT,
  CMD_OP_ALLIANCE_LEAVE,
  CMD_OP_MAP_SKIP_VOTE,
  CMD_OP_CHAT,
  CMD_OP_START_GAME,
  CMD_OP_REAPPLY_ALLIANCES,
  CMD_OP_SHUTDOWN,
  CMD_OP_EXIT,
  /* The manual pause of the bots or of the whole game, and a status line
   * on stderr. WinBoloDS applies all five to its own sim. WinBoloHeadless
   * refuses the four pause ops with an error line in both modes: --server
   * because a server takes pause commands only from its own console or its
   * own -cmd-stdin, and --fast because it ticks the sim with no pause step.
   * pause_status is taken by WinBoloHeadless only in --fast. In WinBoloDS,
   * and in WinBoloHeadless --server while the server's game is paused, the
   * tick stands still, so every queued line is taken at once, whatever its
   * tick (cmdStdinLineDue). */
  CMD_OP_PAUSE_BOTS,
  CMD_OP_RESUME_BOTS,
  CMD_OP_PAUSE_GAME,
  CMD_OP_RESUME_GAME,
  CMD_OP_PAUSE_STATUS,
  /* The player's own pause and resume of the whole game (CMD_PLAYER_PAUSE),
   * sent by WinBoloHeadless --server for its own player, under the server's
   * Pauses per player rules. Refused in --fast, which has no server to send
   * to, and by WinBoloDS, whose own stream has no player. */
  CMD_OP_PLAYER_PAUSE,
  CMD_OP_PLAYER_RESUME,
  CMD_OP__COUNT
} CmdOp;

typedef struct CmdLine {
  uint32_t tick;
  CmdOp    op;
  BYTE     slot;                              /* set_team / set_ready / name_change */
  BYTE     team;                              /* set_team */
  bool     ready;                             /* set_ready */
  BYTE     from;                              /* alliance_request / alliance_accept */
  BYTE     to;                                /* alliance_request / alliance_accept */
  BYTE     dest;                              /* chat — 0xFF broadcast, else slot */
  char     name[PACKET_MAX_PLAYER_NAME];      /* name_change */
  char     body[PACKET_MAX_CHAT_MESSAGE + 1]; /* chat */
  int      lineNumber;                        /* 1-based, for error messages */
} CmdLine;

typedef struct CmdStdin CmdStdin;

/* Open a command stream from the given path. "-" means stdin.
 * Returns NULL on failure (no file, no memory). The harness
 * binary should treat NULL as an immediate exit-with-error. */
CmdStdin *cmdStdinOpen(const char *path);

/* Close and free. Safe to pass NULL. */
void cmdStdinClose(CmdStdin *cs);

/* Look at the next pending command without removing it. Returns
 * true with *out filled if a command is queued; false if EOF.
 * A malformed line is fatal: prints to stderr and exits 2
 * (determinism matters more than recovery). */
bool cmdStdinPeek(CmdStdin *cs, CmdLine *out);

/* Drop the next pending command. Caller invokes after the peek-
 * returned command has been dispatched. */
void cmdStdinConsume(CmdStdin *cs);

/* Whether a queued line is due. A line is due when the game tick has
 * reached its tick. While the whole game is paused the tick stands
 * still, so every queued line is due at once, in file order; a script
 * that wants game time between two lines puts the resume_game first. */
bool cmdStdinLineDue(uint32_t lineTick, uint32_t nowTick, bool gamePaused);

/* Convert a CmdOp to a stable string. Used for error messages
 * and (sparingly) for stderr diagnostics in scenarios that
 * exercise bad-op-for-mode error paths. */
const char *cmdOpName(CmdOp op);

#endif /* CMD_STDIN_H */
