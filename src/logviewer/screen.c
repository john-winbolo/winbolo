/*
 * $Id$
 *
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
*Name:          Screen
*Filename:      screen.c
*Author:        John Morrison
*Creation Date: 28/10/98
*Last Modified:  4/11/98
*Purpose:
*  Provides Interfaces with the front end
*********************************************************/

/* Includes */
#include <math.h>     /* isfinite — a log_RuleSet value */
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#  include <winsock2.h>
#else
#  include <arpa/inet.h>
#endif
#include "lv_global.h"
#include "backend.h"
#include "lv_bolo_map.h"
#include "tiles.h"
#include "lv_pillbox.h"
#include "lv_bases.h"
#include "screencalc.h"
#include "screentank.h"
#include "screenlgm.h"
#include "screenbullet.h"
#include "lv_starts.h"
#include "lv_util.h"
#include "lv_shells.h"
#include "lv_sounddist.h"
#include "lv_players.h"
#include "snapshot.h"
#include "blocks.h"
#include "dns.h"
#include "logviewer.h"
#include "lv_hud.h"
#include "lv_team_colour.h"
#include "lv_bot_chip.h"         /* which chip a bot has in the panels */
#include "lv_overview.h"
#include "lv_tank_status.h"
#include "lv_base_near.h"       /* lvBaseNearPick */
#include "lv_time_fmt.h"
#include "lv_event_flash.h"
#include "lv_dock_clear.h"       /* the middle of the view beside a clear sidebar */
#include "lv_messages.h"
#include "client_command.h"   /* CHAT_DEST_IS_TEAM — a team address */
#include "../gui/lang.h"
#include "../gui/ping_kinds.h"   /* PING_DISPLAY_MS, pingKindMessageId */
#include "cJSON.h"               /* scripts.json, read into g_lv->scripts */
#include "../common/wb_log.h"      /* the warnings a full index or list gives */
#include "sim_rules_names.h"     /* simRulesRuleIndex — a rule's name to its index */
#include "lv_hitbox.h"          /* lvHitboxTankZoneFor */
#include "lv_builder_status.h"   /* the times each builder was away */
#include "lv_ping_view.h"        /* the pings of the log, kept by time */
#include "lv_save_name.h"        /* the players of the whole log, the lobby's map */
#include "lv_first_view.h"       /* the box round everything that is not deep sea */
#include "lv_pill_numbers.h"     /* the number of each pillbox on the map */
#include "lv_lag.h"              /* each player's lag and the lag view's history */
#include "lv_turn_track.h"       /* tanks turning steadily in the 3D view */
#include "lv_scene_feed.h"       /* the whole world as plain bytes, for the 3D view */
#include "lv_shell_owner.h"      /* which player fired each shell, for the lag view */
#include "lv_early_blast.h"      /* own shells explode at once, for the lag view */
#include "shell_lgm_rewind.h"     /* the builders' shorter rewind */
#include "lv_server_check.h"      /* the Server Check of the hit boxes */
#include "builder_check_record.h" /* log_BuilderCheck payload */
#include "lv_pause_line.h"        /* log_Pause / log_Resume payloads and their lines */

/* The middle of the visible map from the start of the view (defined with
 * lv_screenSetViewInset). */
static int lvViewCentrePxX(void);
static int lvViewCentrePxY(void);

/* File-scope pointer to the central LogViewerState */
static LogViewerState *g_lv = NULL;

void lv_screenSetState(LogViewerState *lv) { g_lv = lv; }
LogViewerState *lv_screenGetState(void) { return g_lv; }

/* --- Player lag ---------------------------------------------------------
 * Each player's network lag, as the recording's log_PlayerLag records state
 * it, and the history the lag view ("see what this player saw") draws from.
 *
 * A loaded file's walk collects every record at the time playback reads it,
 * and playback adds what it reads too, which on a live feed is the only
 * collector. A record at a time the track already holds changes nothing more.
 * The value at a time is the last record at or before it, so a seek in either
 * direction finds it.
 *
 * The history is a ring of where the map drew each tank, each builder and
 * each shell, one frame for each entry playback plays (lv_screenLogTick).
 * Each frame also keeps every pillbox as it was drawn and the map squares
 * that changed in that entry.
 *
 * With the view on, the map draws the tanks and the shells
 * from the frame that is the chosen player's rewind older than the playhead:
 * the server rewinds the other tanks by that much when it tests that
 * player's tank shells, and that player's client drew them that far back
 * (it draws them between two snapshots), so it is where that player's screen
 * showed them. The chosen player's own tank is drawn at the present, where
 * that player's own screen had it.
 *
 * The pillboxes and the map squares are not drawn between two snapshots: a
 * client puts each change on its screen when the change gets there. So when
 * the player's input reaches the server at the playhead, the newest of them
 * that player had was one round trip old, and the view draws them from the
 * frame that is the player's round trip older than the playhead
 * (lv_lagRttBackMs). The pillboxes come from that frame. The builders come
 * from it too, every one, the chosen player's own as well: a client puts its
 * own builder where each snapshot says when the snapshot gets there
 * (src/bolo/client_snapshot.c), and the others' builders where the newest
 * snapshot says (interpGetLgm), not between two snapshots as tanks. Where
 * the history has no frame that old, the builders are drawn at the present,
 * as the pillboxes are. What the server tested stays at the server's
 * builder rewind (shellLgmRewind of the rewind, one entry less than tanks):
 * the hit box of each builder (lv_playersMakeScreenLgmTested) and the
 * Server Check (lv_scEstimateTick, log_BuilderCheck). The map is a
 * drawing copy of the present map with the changes of every newer frame
 * undone (lv_lagMapUndo); the map itself is never changed. Where one of
 * those frames had more changes than it keeps (LV_LAG_SQUARES_MAX), the map
 * is drawn at the present. The bases are drawn at the present.
 *
 * A seek back starts its decode far enough before the target to fill the
 * ring (lv_screenSeekToAbsoluteMs). Where the ring has no frame for the
 * time, the map draws the present and the banner says so.
 *
 * Memory: a frame is 2668 bytes, so the ring of 32 is 85,384 bytes.
 * The map at the frame before (s_lagMapPrev) and the drawing copy
 * (s_lagMapDraw) are 131,072 bytes each: 65,536 of squares and as many of
 * ground heights, which are copied with them and never change. */
#define LV_LAG_HISTORY_MS ((uint32_t) LV_LAG_FRAMES * LV_LAG_ENTRY_MS)
static LvLagTrack s_lagTracks[LV_LAG_SLOTS];
static bool       s_lagAny      = FALSE;  /* some record was read */
static LvLagRing  s_lagRing;
/* The records round a snapshot that are no game tick. The server writes a
   snapshot inside one game tick (logWriteSnapshot, logWriteTick in
   src/bolo/log.c): first the events the tick had queued, its shells among
   them, as a block of their own; then the snapshot; then a block that holds
   log_EntityMasks; and at the end of the tick a block with what was queued
   after the snapshot, which is log_ServerTick. The viewer plays each of
   these as a 20 ms tick with the shell list cleared (lv_screenLogTick), but
   the game did not move in the last three: the shells are one step on only
   in the block after them.

   So those three take no frame in the history: the snapshot, and each block
   straight after a tick that took none which holds log_EntityMasks or
   log_ServerTick and no shell. A block with a shell record is always a
   frame. s_lagSkipFirstMs and s_lagSkipLastMs are the playhead times of the
   first and the last tick of the newest such run. During the run the lag
   view draws as at the tick before it (lv_lagNowMs), and the frame after
   the run finds its shells' owners against the frame before it
   (lv_lagFindShellOwners). Without this the history had frames with no
   shells: the chosen player's shells in flight lost their owner, were not
   drawn for the rewind length, and had a false early explosion. */
static bool       s_lagSkipped = FALSE;
static uint32_t   s_lagSkipFirstMs;
static uint32_t   s_lagSkipLastMs;
/* What the block of the tick being played held, for the test above. */
static bool       s_tickSawShell = FALSE;
static bool       s_tickSawEntityMasks = FALSE;
static bool       s_tickSawServerTick = FALSE;
/* The map as the newest frame had it, which the next frame's changed
   squares are found against (lv_lagMapDiff). It is made the same as the map
   when the ring starts again. */
static struct mapObj s_lagMapPrev;
/* The map as the lag view draws it: the present map with the newer frames'
   changes undone. Made again for each draw (lv_screenUpdateView). */
static struct mapObj s_lagMapDraw;
BOLO_STATIC_ASSERT(sizeof(((struct mapObj *) 0)->mapItem) ==
                       (size_t) LV_LAG_MAP_SIDE * LV_LAG_MAP_SIDE,
                   lv_lag_map_is_side_by_side);
BOLO_STATIC_ASSERT(LV_LAG_PILLS_MAX == MAX_PILLS, lv_lag_pills_are_max_pills);
static int        s_lagViewSlot = -1;     /* the chosen player, -1 for off */
/* Each slot's joins (log_PlayerJoined), by the time they were read: the
   load walk notes them, and playback notes them again with the duplicate
   check, as it does the lag records. Only the time is used. */
static LvLagTrack s_lagJoins[LV_LAG_SLOTS];
/* The join the chosen player was in when chosen: the index in that slot's
   s_lagJoins of the last join at or before the playhead, or -1 for a player
   who came with a snapshot and had no join yet. A slot that a different
   player later sits in has a later join, so it is not taken for the one
   that was picked. A rename keeps the join, so the view stays on. */
static int        s_lagViewJoin = -1;
/* The "Player Lag View" preference (LV_LAG_PREF_KEY in lv_lag.h). Off until
   each host's setup (lvHostSetupCore) reads it from the preferences file, or
   the menu's preferences change it; a load does not change it. While it is
   off the records are still read, but the panels show none of them, the
   view stays off, playback notes no history frames and a seek starts its
   decode where it always did. */
static bool       s_lagFeature  = FALSE;

/* The notes of the lag view's notice (lv_lagNoticeStep). */
static bool        s_lagNoteHave = FALSE;  /* the notes below are of the step before */
static uint32_t    s_lagNotePlayMs;        /* the playhead at that step */
static uint32_t    s_lagNoteFrameMs;       /* the frame the view drew there */
static int         s_lagNoteSlot = -1;
static int         s_lagNoteJoin = -1;
static bool        s_lagNoteRecHave = FALSE;
static LvLagRecord s_lagNoteRec;
/* Set while a forward seek of one step ticks on, so that step counts as
   play. */
static bool        s_lagNoteOneStepSeek = FALSE;
/* The newest notice, and a count that goes up with each new one. */
static LvLagNotice s_lagNotice;
static uint32_t    s_lagNoticeSerial = 0;

/* --- Overrun records ----------------------------------------------------
 * The server's timing and each bot's overruns, as the recording's
 * log_OverrunStats records state them (overrun_record.h). Collected the way
 * the lag records are: by the load's walk and by playback, which on a live
 * feed is the only collector. Shown whatever the "Player Lag View"
 * preference says, because they are not part of the lag view. */
static LvOverrunTrack s_overrunTrack;

/* Take one log_OverrunStats payload of len bytes at ms. */
static void lv_overrunRecordRead(uint32_t ms, const BYTE *b, int len) {
  OverrunRecord rec;
  if (overrunRecordDecode(b, len, &rec)) {
    lv_overrunTrackAdd(&s_overrunTrack, ms, &rec);
  }
}

/* Read the payload at the cursor, evLen bytes, into the track at ms. The
   caller sets the cursor to the frame's end after. FALSE when the bytes are
   not there. */
static bool lv_overrunReadPayload(uint32_t ms, unsigned short evLen) {
  BYTE b[OVERRUN_RECORD_MAX_BYTES];
  int want = evLen < (unsigned short) sizeof(b) ? (int) evLen : (int) sizeof(b);
  if (evLen < OVERRUN_RECORD_HEAD_BYTES) {
    return TRUE;   /* too short to be one: consumed and ignored */
  }
  if (logReadBytes(b, want) != want) {
    return FALSE;
  }
  lv_overrunRecordRead(ms, b, want);
  return TRUE;
}

/* --- Slow tick records ---------------------------------------------------
 * Each server frame that took more than 20 ms or started late, as the
 * recording's log_SlowTick records state them (slow_tick_record.h).
 * Collected by the load's walk and by playback, as the overrun records are.
 * Playback also posts each one as a line of the events panel. */
static LvSlowTickTrack s_slowTickTrack;

/* Read the payload at the cursor, evLen bytes, into rec. FALSE when the
   bytes are not there; *ok is FALSE when they are there but are not a
   record (too short, or version 0), which is consumed and ignored. */
static bool lv_slowTickReadPayload(unsigned short evLen, SlowTickRecord *rec, bool *ok) {
  BYTE b[SLOW_TICK_RECORD_BYTES];
  *ok = FALSE;
  if (evLen < SLOW_TICK_RECORD_BYTES) {
    return TRUE;   /* too short to be one: consumed and ignored */
  }
  if (logReadBytes(b, SLOW_TICK_RECORD_BYTES) != SLOW_TICK_RECORD_BYTES) {
    return FALSE;
  }
  *ok = slowTickRecordDecode(b, SLOW_TICK_RECORD_BYTES, rec);
  return TRUE;
}

/* Append one part of a slow tick line, "<part> N", when it is 1 ms or more
   after rounding, with the translation's separator (STR_LV_SLOW_TICK_PART_SEP)
   before every part but the first. always: append it whatever its size. */
static void lv_slowTickAppendPart(char *body, size_t size, bool *first,
                                  langid id, uint32_t tenths, bool always) {
  MessageArgs args = {0};
  size_t used = strlen(body);
  args.number = (int)((tenths + 5u) / 10u);
  if (args.number == 0 && !always) {
    return;
  }
  if (used < size) {
    snprintf(body + used, size - used, "%s%s",
             *first ? "" : langGetText(STR_LV_SLOW_TICK_PART_SEP),
             langGetTextFmt(id, &args));
  }
  *first = FALSE;
}

/* The events panel line for one slow tick record: "Server overrun: tick
   30498 took 61 ms (bots 4, sim 2, ...)", every part of 1 ms or more and
   "other" always, then the late start when the record says so. The brackets
   and the comma are the translation's: STR_LV_SLOW_TICK ends with the
   opening bracket and STR_LV_SLOW_TICK_PARTS_END is the closing one. The
   line is of its own kind (LV_EVK_OVERRUN), so the events filter can hide
   them all. */
static void lv_slowTickPostLine(const SlowTickRecord *rec) {
  char body[512];
  MessageArgs args = {0};
  bool first = TRUE;
  size_t used;

  args.number = (int)rec->tick;
  args.number2 = (int)((rec->total + 5u) / 10u);
  snprintf(body, sizeof(body), "%s", langGetTextFmt(STR_LV_SLOW_TICK, &args));
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_NET_RECV, rec->netRecv, FALSE);
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_LOCK, rec->lockWait, FALSE);
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_BOTS, rec->bots, FALSE);
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_SIM, rec->sim, FALSE);
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_SCENARIO, rec->scenario, FALSE);
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_RECORDING, rec->recording, FALSE);
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_NET_SEND, rec->netSend, FALSE);
  lv_slowTickAppendPart(body, sizeof(body), &first, STR_LV_SLOW_TICK_PART_OTHER, rec->other, TRUE);
  used = strlen(body);
  if (used < sizeof(body)) {
    snprintf(body + used, sizeof(body) - used, "%s",
             langGetText(STR_LV_SLOW_TICK_PARTS_END));
  }
  if (rec->flags & SLOW_TICK_FLAG_LATE) {
    MessageArgs late = {0};
    late.number = (int)((rec->gap + 5u) / 10u);
    late.number2 = (int)((rec->pause + 5u) / 10u);
    used = strlen(body);
    if (used < sizeof(body)) {
      snprintf(body + used, sizeof(body) - used, "%s",
               langGetTextFmt(STR_LV_SLOW_TICK_LATE, &late));
    }
  }
  lv_messageTagOverrun((int)slowTickRecordSizeMs(rec));
  lv_messageAddText(LV_EVK_OVERRUN, body);
}

bool lv_screenSlowTickNear(uint32_t ms, uint32_t withinMs, LvSlowTickNow *out) {
  const LvSlowTickEntry *e;

  if (out == NULL) {
    return FALSE;
  }
  memset(out, 0, sizeof(*out));
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return FALSE;
  }
  out->recorded = (s_slowTickTrack.count > 0);
  e = lv_slowTickTrackNear(&s_slowTickTrack, ms, withinMs);
  if (e == NULL) {
    return FALSE;
  }
  out->has = TRUE;
  out->ms = e->ms;
  out->rec = e->rec;
  return TRUE;
}

int lv_screenSlowTickCount(void) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return 0;
  }
  return s_slowTickTrack.count;
}

void lv_screenOverrunNow(LvOverrunNow *out) {
  const LvOverrunEntry *e;

  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return;
  }
  out->recorded = (s_overrunTrack.count > 0);
  e = lv_overrunTrackAt(&s_overrunTrack, g_lv->timeRunning);
  if (e != NULL) {
    out->has = TRUE;
    out->ms = e->ms;
    out->rec = e->rec;
  }
}

/* --- Bot host records --------------------------------------------------
 * What the server's bot placement measured and chose for each host, as the
 * recording's log_BotHostData records state them (bothost_record.h).
 * Collected the way the overrun records are: by the load's walk and by
 * playback, which on a live feed is the only collector. */
static LvBotHostTrack s_botHostTrack;

/* Read the payload at the cursor, evLen bytes, into the track at ms. The
   caller sets the cursor to the frame's end after. FALSE when the bytes are
   not there. */
static bool lv_botHostReadPayload(uint32_t ms, unsigned short evLen) {
  BYTE b[BOTHOST_RECORD_MAX_BYTES];
  int want = evLen < (unsigned short) sizeof(b) ? (int) evLen : (int) sizeof(b);
  if (want < 3) {
    return TRUE;   /* too short to be one: consumed and ignored */
  }
  if (logReadBytes(b, want) != want) {
    return FALSE;
  }
  lv_botHostTrackAddPayload(&s_botHostTrack, ms, b, want);
  return TRUE;
}

const LvBotHostTrack *lv_screenBotHostTrack(void) {
  return &s_botHostTrack;
}

static void lv_scReset(void);   /* the Server Check, below */

/* Drop the records, the history and the view, as every load and close
   does. The overrun and bot host records go with them, and the Server
   Check's checks. */
static void lv_lagReset(void) {
  int i;
  for (i = 0; i < LV_LAG_SLOTS; i++) {
    lv_lagTrackClear(&s_lagTracks[i]);
  }
  s_lagAny = FALSE;
  lv_lagRingClear(&s_lagRing);
  s_lagSkipped = FALSE;
  s_lagViewSlot = -1;
  s_lagViewJoin = -1;
  s_lagNoteHave = FALSE;
  memset(&s_lagNotice, 0, sizeof(s_lagNotice));
  for (i = 0; i < LV_LAG_SLOTS; i++) {
    lv_lagTrackClear(&s_lagJoins[i]);
  }
  lv_overrunTrackClear(&s_overrunTrack);
  lv_scReset();
  lv_slowTickTrackClear(&s_slowTickTrack);
  lv_botHostTrackClear(&s_botHostTrack);
}

/* Take one log_PlayerLag payload's first four bytes (the player, the RTT as
   a big-endian u16 and the rewind) into its player's track at ms. */
static void lv_lagRecordRead(uint32_t ms, const BYTE *b) {
  BYTE slot = b[0];
  if (slot >= LV_LAG_SLOTS || slot >= MAX_TANKS) {
    return;
  }
  if (lv_lagTrackAdd(&s_lagTracks[slot], ms,
                     (uint16_t) (((unsigned) b[1] << 8) | b[2]), b[3], TRUE)) {
    s_lagAny = TRUE;
  }
}

/* What the shell owner matcher did since the viewer started, for the
   recording check in the unit tests. */
static LvShellOwnerStats s_lagOwnerStats;

void lv_screenLagShellOwnerStats(LvShellOwnerStats *out) {
  if (out != NULL) {
    *out = s_lagOwnerStats;
  }
}

/* A shell or tank place in world units, as the matcher takes it. */
static int32_t lv_lagWorld(BYTE m, BYTE p) {
  return (int32_t) m * 256 + (int32_t) p * 16;
}

/* Every player's early blasts, so the list is right at once when the view
   moves to another player. */
static LvEarlyBlastList  s_earlyBlastList;
/* The list keeps each early blast for as long as the oldest frame the lag
   view can draw needs it, for up to LV_EARLY_BLAST_TANKS players. */
BOLO_STATIC_ASSERT(LV_LAG_HISTORY_MS <= LV_EARLY_BLAST_HISTORY_MS,
                   lv_early_blast_keeps_lag_history);
BOLO_STATIC_ASSERT(MAX_TANKS <= LV_EARLY_BLAST_TANKS, lv_early_blast_every_tank);

/* "See What the Selected Player Saw" always draws the selected player's
   own shells from the present frame (lv_shell_owner.h) and their early
   blasts (lv_early_blast.h): both are on exactly while the view is on
   (s_lagViewSlot >= 0), with no menu item and no preference. */

void lv_screenEarlyBlastStats(LvEarlyBlastStats *out) {
  if (out != NULL) {
    *out = s_earlyBlastList.stats;
  }
}

/* Note the own shells that ended at the newest frame f, and find the
   server explosion of each one that is still looked for. prev and cur are
   the shells of the entry before and of f, as the owner matcher had them;
   nPrev is 0 when there is no entry before. A frame that starts the ring
   again (a seek) drops every early blast held. */
static void lv_lagEarlyBlastTick(const LvLagFrame *f, const LvShellPt *prev,
                                 const int8_t *prevOwner, int nPrev,
                                 const LvShellPt *cur, int nCur) {
  LvBlastPt expl[LV_LAG_SHELLS_MAX];
  int nExpl = 0, i, missed;
  uint32_t missMs = 0;

  if (s_lagRing.count <= 1) {
    lv_earlyBlastListClear(&s_earlyBlastList);
  }
  for (i = 0; i < f->shellCount; i++) {
    if (lv_earlyBlastIsExplFrame(f->shells[i].frame)) {
      expl[nExpl].wx = lv_lagWorld(f->shells[i].mx, f->shells[i].px);
      expl[nExpl].wy = lv_lagWorld(f->shells[i].my, f->shells[i].py);
      expl[nExpl].frame = f->shells[i].frame;
      nExpl++;
    }
  }
  /* Every player's, but only the viewed player's misses are printed, and
     only while the view draws early blasts. */
  missed = lv_earlyBlastListTick(&s_earlyBlastList, f->ms, prev, prevOwner, nPrev, cur, nCur,
                                 expl, nExpl, s_lagViewSlot, &missMs);
  if (missed > 0 && s_lagViewSlot >= 0) {
    fprintf(stderr,
            "logviewer: early blast: no server explosion for player %d's shell at %u ms "
            "(%u of %u owned shells of all players with none)\n",
            s_lagViewSlot, (unsigned) missMs, (unsigned) s_earlyBlastList.stats.missed,
            (unsigned) s_earlyBlastList.stats.ended);
  }
}

/* --- Server Check ---------------------------------------------------------
 * What the server tested when a shell's blast came near a builder
 * (lv_server_check.h), drawn with the hit boxes (draw.c). A recording with
 * log_BuilderCheck records gives the exact checks: playback adds each one
 * at the time it is read. A recording with none gets an estimate, made as
 * the lag history takes each frame (lv_scEstimateTick). Each check stays
 * for LV_SC_SHOW_MS of playback time. */
static LvServerCheck s_scList[LV_SC_MAX];
static int           s_scN = 0;
/* The recording has log_BuilderCheck records: the load's walk found one,
   or playback read one. No estimate is made then. */
static bool          s_scRecorded = FALSE;
/* The hit boxes are on: checks are kept and the lag history takes frames
   for the estimate. */
static bool          s_scOn = FALSE;

void lv_screenSetServerCheck(int on) {
  s_scOn = on ? TRUE : FALSE;
  if (!s_scOn) {
    s_scN = 0;
  }
}

/* Drop the checks, for a load and a close. */
static void lv_scReset(void) {
  s_scN = 0;
  s_scRecorded = FALSE;
}

/* Keep check c. Checks that have ended, or that start after c (playback
   went back), go first. A check the same as one held (a seek decodes the
   same records again) is not kept twice. When the list is full, the
   oldest goes. */
static void lv_scAdd(const LvServerCheck *c) {
  int i, n = 0, oldest = 0;
  for (i = 0; i < s_scN; i++) {
    const LvServerCheck *h = &s_scList[i];
    if (h->startMs > c->startMs || c->startMs - h->startMs >= LV_SC_SHOW_MS) {
      continue;
    }
    if (h->startMs == c->startMs && h->builder == c->builder && h->blastX == c->blastX &&
        h->blastY == c->blastY && h->exact == c->exact) {
      return;
    }
    s_scList[n++] = *h;
  }
  s_scN = n;
  if (s_scN >= LV_SC_MAX) {
    for (i = 1; i < s_scN; i++) {
      if (s_scList[i].startMs < s_scList[oldest].startMs) {
        oldest = i;
      }
    }
    s_scList[oldest] = *c;
    return;
  }
  s_scList[s_scN++] = *c;
}

/* Read one log_BuilderCheck payload of evLen bytes at the cursor, at ms.
   The caller sets the cursor to the frame's end after. */
static void lv_scReadRecord(uint32_t ms, unsigned short evLen) {
  BYTE b[64];
  int want = evLen < (unsigned short) sizeof(b) ? (int) evLen : (int) sizeof(b);
  BuilderCheckRecord r;
  LvServerCheck c;

  s_scRecorded = TRUE;
  if (!s_scOn || want < BUILDER_CHECK_RECORD_BYTES || logReadBytes(b, want) != want) {
    return;
  }
  if (builderCheckRecordDecode(b, want, &r)) {
    lvServerCheckFromRecord(&r, ms, &c);
    lv_scAdd(&c);
  }
}

int lv_screenServerChecks(LvServerCheck *out, int max, uint32_t *nowMs) {
  int i, n = 0;
  if (g_lv == NULL || !s_scOn) {
    return 0;
  }
  if (nowMs != NULL) {
    *nowMs = g_lv->timeRunning;
  }
  for (i = 0; i < s_scN && n < max; i++) {
    if (lvServerCheckAlpha(s_scList[i].startMs, g_lv->timeRunning) > 0.0) {
      out[n++] = s_scList[i];
    }
  }
  return n;
}

/* The terrain square (x, y) had before frame f: the was of f's change of
   that square, or the map now when f did not change it. */
static BYTE lv_scSquareBefore(const LvLagFrame *f, BYTE x, BYTE y) {
  int i;
  for (i = 0; i < (int) f->squareCount && i < LV_LAG_SQUARES_MAX; i++) {
    if (f->squares[i].x == x && f->squares[i].y == y) {
      return f->squares[i].was;
    }
  }
  return lv_mapGetPos(&g_lv->mp, x, y);
}

/* A builder's place in a frame, in world units, and whether he is out:
   out of his tank, and not on his parachute. */
static bool lv_scLgmAt(const LvLagFrame *f, int slot, int32_t *wx, int32_t *wy) {
  const LvLagLgm *l = &f->lgm[slot];
  *wx = lv_lagWorld(l->mx, l->px);
  *wy = lv_lagWorld(l->my, l->py);
  return l->out && l->frame != LGM_HELICOPTER_FRAME;
}

/* The frame of the step just before f in the lag history, or NULL when
   the ring has none (f is the first frame after a load or a seek). */
static const LvLagFrame *lv_scStepBefore(const LvLagFrame *f) {
  const LvLagFrame *prev;
  if (f->ms < LV_LAG_ENTRY_MS) {
    return NULL;
  }
  prev = lv_lagRingFind(&s_lagRing, f->ms - LV_LAG_ENTRY_MS);
  return (prev != NULL && prev->ms == f->ms - LV_LAG_ENTRY_MS) ? prev : NULL;
}

/* The builder's present place for a blast new at frame f: his place at f.
   The server moves the builders (lgmUpdate) before the shells
   (shellsUpdate), so f has his place after his move, the place the server
   tested. But when the blast killed him, f already has him on his
   parachute: then the place is the one of the step before (before), the
   last place on foot the recording has. A builder who went into his tank
   at f is not out when the shells move, so he stays not out. */
static bool lv_scLgmPresent(const LvLagFrame *f, const LvLagFrame *before, int slot,
                            int32_t *wx, int32_t *wy) {
  const LvLagLgm *l = &f->lgm[slot];
  if (lv_scLgmAt(f, slot, wx, wy)) {
    return TRUE;
  }
  if (before != NULL && l->out && l->frame == LGM_HELICOPTER_FRAME) {
    int32_t bx, by;
    if (lv_scLgmAt(before, slot, &bx, &by)) {
      *wx = bx;
      *wy = by;
      return TRUE;
    }
  }
  return FALSE;
}

/* Whether a builder the blast killed (lv_scLgmPresent) stood on square
   (x, y) in the step before. */
static bool lv_scBuilderDiedOn(const LvLagFrame *f, const LvLagFrame *before, BYTE x, BYTE y) {
  int slot;
  if (before == NULL) {
    return FALSE;
  }
  for (slot = 0; slot < LV_LAG_SLOTS && slot < MAX_TANKS; slot++) {
    int32_t wx, wy;
    if (!lv_scLgmAt(f, slot, &wx, &wy) && lv_scLgmPresent(f, before, slot, &wx, &wy) &&
        (wx >> 8) == x && (wy >> 8) == y) {
      return TRUE;
    }
  }
  return FALSE;
}

/* Whether a pillbox was on square (x, y) when the server tested the
   builders, and whether it had armour: the pillboxes now, less one put
   down in f's step by a builder the blast killed there. He drops the
   pillbox he holds after the test. A tank the shell killed drops his
   pillboxes when the shell hits, before the test, so those count. */
static void lv_scPillAt(const LvLagFrame *f, const LvLagFrame *before, BYTE x, BYTE y,
                        bool *exists, bool *alive) {
  const bool dropped = lv_scBuilderDiedOn(f, before, x, y);
  BYTE count;
  *exists = FALSE;
  *alive = FALSE;
  for (count = 0; count < g_lv->pb->numPills; count++) {
    const pillbox *p = &g_lv->pb->item[count];
    if (g_lv->pb->active[count] == FALSE || p->inTank != FALSE || p->x != x || p->y != y) {
      continue;
    }
    if (dropped && count < before->pillCount && count < LV_LAG_PILLS_MAX &&
        (before->pills[count].inTank || before->pills[count].x != x ||
         before->pills[count].y != y)) {
      continue;   /* the dead builder's pillbox, put down after the test */
    }
    *exists = TRUE;
    if (p->armour > 0) {
      *alive = TRUE;
    }
  }
}

/* The estimate for frame f, the newest of the lag history, for a recording
   with no log_BuilderCheck records. Each explosion new at f is a blast: its
   point is the explosion record and half a square. The early blast list
   gives the shooter of a player's shell; an explosion it does not match
   has no shooter and no rewind, as a pillbox's shell. The rewind is the
   shooter's PlayerLag rewind at f, less SHELL_LGM_REWIND_LESS, and the
   tested place is the builder's place that many entries back. For every
   builder out (now, or at the tested frame) whose tested or present place
   is on the blast's square or one of its eight neighbours, the engine's
   test is made again (lvServerCheckEstimate) by the rule of the
   recording's version. A builder the blast killed is on his parachute at
   f: his present place is his place of the step before
   (lv_scLgmPresent), and the pillbox he dropped there is not on the
   blast's square for the test (lv_scPillAt). */
static void lv_scEstimateTick(const LvLagFrame *f) {
  int i, k, slot, rule;
  const LvLagFrame *before;
  if (!s_scOn || s_scRecorded || g_lv->mp == NULL) {
    return;
  }
  rule = lvServerCheckRuleFor(g_lv->versionMajor, g_lv->versionMinor, g_lv->versionRevision);
  before = lv_scStepBefore(f);
  for (i = 0; i < f->shellCount; i++) {
    const LvLagShell *sh = &f->shells[i];
    int32_t ex, ey, bx, by;
    uint8_t shooter = BUILDER_CHECK_NONE;
    int rewind = 0;
    bool squareHit, solid, pill, pillAlive;
    BYTE sx, sy, pos;
    const LvLagFrame *back = NULL;

    if (!sh->isNew) {
      continue;
    }
    ex = lv_lagWorld(sh->mx, sh->px);
    ey = lv_lagWorld(sh->my, sh->py);
    bx = ex + LV_EARLY_BLAST_EXPL_OFFSET;
    by = ey + LV_EARLY_BLAST_EXPL_OFFSET;
    if (bx < 0 || by < 0 || bx > 0xFFFF || by > 0xFFFF) {
      continue;
    }
    squareHit = lv_earlyBlastIsSquareMiddle(ex, ey);
    for (k = 0; k < LV_EARLY_BLAST_MAX; k++) {
      const LvEarlyBlast *b = &s_earlyBlastList.b[k];
      if (b->used && b->matched && b->explMs == f->ms && b->explX == ex && b->explY == ey &&
          b->owner >= 0 && b->owner < MAX_TANKS) {
        shooter = (uint8_t) b->owner;
        /* A player's shell hit the thing on a square when its early blast
           moved to the square middle (lv_earlyBlastMatch). */
        squareHit = squareHit && b->wx == ex && b->wy == ey;
        break;
      }
    }
    if (shooter != BUILDER_CHECK_NONE) {
      const LvLagRecord *rec = lv_lagTrackAt(&s_lagTracks[shooter], f->ms);
      if (rec != NULL) {
        rewind = (int) shellLgmRewind(rec->rewind);
      }
    }
    if (rewind > 0 && f->ms >= (uint32_t) rewind * LV_LAG_ENTRY_MS) {
      back = lv_lagRingFind(&s_lagRing, f->ms - (uint32_t) rewind * LV_LAG_ENTRY_MS);
      if (back != NULL && back->ms != f->ms - (uint32_t) rewind * LV_LAG_ENTRY_MS) {
        back = NULL;   /* no frame of that entry: the server tests the present */
      }
    }
    sx = (BYTE) (bx >> 8);
    sy = (BYTE) (by >> 8);
    pos = lv_scSquareBefore(f, sx, sy);
    lv_scPillAt(f, before, sx, sy, &pill, &pillAlive);
    solid = lvServerCheckSolid(rule, squareHit, pos == BUILDING || pos == HALFBUILDING, pill,
                               pillAlive, lv_basesExistPos(&g_lv->bs, sx, sy) != FALSE);
    for (slot = 0; slot < LV_LAG_SLOTS && slot < MAX_TANKS; slot++) {
      int32_t px, py, tx, ty;
      bool nowOut = lv_scLgmPresent(f, before, slot, &px, &py);
      bool seenOut = nowOut;
      LvServerCheck c;

      tx = px;
      ty = py;
      if (back != NULL) {
        seenOut = lv_scLgmAt(back, slot, &tx, &ty);
        if (!seenOut) {
          tx = px;
          ty = py;
        }
      }
      if (!nowOut && !seenOut) {
        continue;
      }
      if (!builderCheckNearSquare(tx >> 8, ty >> 8, sx, sy) &&
          !builderCheckNearSquare(px >> 8, py >> 8, sx, sy)) {
        continue;
      }
      lvServerCheckEstimate(&c, (uint8_t) slot, shooter, back != NULL ? rewind : 0, bx, by,
                            tx, ty, px, py, solid, g_lv->rules.lgmBlastShape,
                            g_lv->rules.pillRange, f->ms);
      if (back != NULL && !seenOut) {
        /* The shooter's screen showed him in his tank: no test. */
        c.result = BUILDER_CHECK_NOT_TESTED;
      }
      lv_scAdd(&c);
    }
  }
}

/* The dot at the centre of each new explosion (Hit Boxes, draw.c). An
   explosion is new when the step before had no explosion at its place
   (lvHitboxNewBlasts). g_lv->shs holds the shells of one step only, so
   the explosions of the step before are kept here when the list is
   emptied for the next step. A time of LV_SHS_NO_MS is not known.

   A recording does not have a record at every playback step: some steps
   have none at all (the server wrote two ticks in one step), and the
   viewer then has no shell for that step. Such a step is passed over: the
   explosions kept are those of the last step that had a shell. An
   explosion of that step cannot have ended in the empty steps unseen, as
   it lasts much longer, and a new one starts at frame 8 or 7, above every
   old one that could still be there. After LV_SHS_BLAST_LIFE_MS every
   explosion kept has surely ended. */
#define LV_SHS_NO_MS UINT32_MAX
/* The playback step: lv_screenLogTick moves the clock this far. */
#define LV_SHS_STEP_MS 20u
/* Longer than any explosion lasts: 8 frames of 60 ms, and up to 3 more
   steps round a snapshot in which the game did not move. */
#define LV_SHS_BLAST_LIFE_MS (2u * (uint32_t) LV_EARLY_BLAST_LIFE_MS)
BOLO_STATIC_ASSERT(LV_SHS_BLAST_LIFE_MS > (uint32_t) LV_EARLY_BLAST_LIFE_MS + 3u * LV_SHS_STEP_MS,
                   lv_shs_blast_life_covers_snapshot_steps);
/* A seek starts the decode this far back, for the lag history too. After
   the restore, a run of steps with no shell makes the step before known
   only when it is longer than LV_SHS_BLAST_LIFE_MS, counted from the first
   step after the snapshot. That step is one step after the snapshot, and
   the step before the target must be known: thus two steps more. */
#define LV_SHS_SEEK_LEAD_MS (LV_SHS_BLAST_LIFE_MS + 2u * LV_SHS_STEP_MS)
BOLO_STATIC_ASSERT(LV_LAG_HISTORY_MS <= LV_SHS_SEEK_LEAD_MS, lv_seek_lead_covers_lag_history);
static LvHitBlastRec s_blastPrev[LV_HITBOX_BLAST_PREV_MAX];
static int      s_blastPrevN = 0;
/* The step before had more explosions than s_blastPrev holds. */
static bool     s_blastPrevFull = FALSE;
/* The time of the step s_blastPrev is of, and of the step g_lv->shs is of. */
static uint32_t s_blastPrevMs = LV_SHS_NO_MS;
static uint32_t s_shsMs = LV_SHS_NO_MS;
/* While no step before is known: the time of the step that started the
   run of steps with no shell. A run longer than LV_SHS_BLAST_LIFE_MS
   makes the step before known: it had no explosion. */
static uint32_t s_blastUnknownMs = LV_SHS_NO_MS;
/* The new explosions of the last map lv_screenUpdate drew, in map
   squares and art pixels (lv_screenNewBlasts). */
#define LV_NEW_BLAST_MAX 256
static LvHitBlastRec s_newBlast[LV_NEW_BLAST_MAX];
static int      s_newBlastN = 0;

BOLO_STATIC_ASSERT(LV_LAG_SHELLS_MAX <= LV_HITBOX_BLAST_PREV_MAX, lv_lag_shells_fit_new_blasts);

/* No step before is known: the next step shows no dot. For a new log. */
static void lv_screenShellsForget(void) {
  s_blastPrevN = 0;
  s_blastPrevFull = FALSE;
  s_blastPrevMs = LV_SHS_NO_MS;
  s_shsMs = LV_SHS_NO_MS;
  s_blastUnknownMs = LV_SHS_NO_MS;
  s_newBlastN = 0;
}

/* Empty g_lv->shs for the step at g_lv->timeRunning, which is ticks steps
   after the step it held, and keep the explosions of that step. When the
   clock has not moved (a tick after the end of the log), or the list is
   not of the step ticks before (a seek put playback on a snapshot), the
   step before is not known. A list with no shell at all keeps the
   explosions kept before (see LV_SHS_BLAST_LIFE_MS). */
static void lv_screenShellsReset(uint32_t ticks) {
  shells q;

  if (s_shsMs == LV_SHS_NO_MS || g_lv->timeRunning == s_shsMs ||
      g_lv->timeRunning != s_shsMs + LV_SHS_STEP_MS * ticks) {
    s_blastPrevN = 0;
    s_blastPrevFull = FALSE;
    s_blastPrevMs = LV_SHS_NO_MS;
    s_shsMs = (g_lv->timeRunning == s_shsMs) ? LV_SHS_NO_MS : g_lv->timeRunning;
    s_blastUnknownMs = s_shsMs;
  } else if (g_lv->shs == NULL) {
    if (s_blastPrevMs == LV_SHS_NO_MS && s_blastUnknownMs != LV_SHS_NO_MS &&
        g_lv->timeRunning - s_blastUnknownMs > LV_SHS_BLAST_LIFE_MS) {
      /* No shell for longer than an explosion lasts: none is there. */
      s_blastPrevN = 0;
      s_blastPrevFull = FALSE;
      s_blastPrevMs = s_shsMs;
    }
    s_shsMs = g_lv->timeRunning;
  } else {
    s_blastPrevN = 0;
    s_blastPrevFull = FALSE;
    for (q = g_lv->shs; q != NULL; q = q->next) {
      if (!lvHitboxIsBlastFrame(q->frame)) {
        continue;
      }
      if (s_blastPrevN >= LV_HITBOX_BLAST_PREV_MAX) {
        s_blastPrevFull = TRUE;
        break;
      }
      s_blastPrev[s_blastPrevN].mx = q->mx;
      s_blastPrev[s_blastPrevN].my = q->my;
      s_blastPrev[s_blastPrevN].px = q->px;
      s_blastPrev[s_blastPrevN].py = q->py;
      s_blastPrev[s_blastPrevN].frame = q->frame;
      s_blastPrevN++;
    }
    s_blastPrevMs = s_shsMs;
    s_shsMs = g_lv->timeRunning;
  }
  lv_shellsDestroy(&g_lv->shs);
  g_lv->shs = lv_shellsCreate();
}

/* Add to s_newBlast the explosions of cur that lvHitboxNewBlasts finds
   new against prev. */
static void lv_screenNoteNewBlasts(const LvHitBlastRec *prev, int nPrev, bool havePrev,
                                   const LvHitBlastRec *cur, int nCur) {
  uint8_t isNew[LV_NEW_BLAST_MAX];
  int i;

  if (nCur > LV_NEW_BLAST_MAX) {
    nCur = LV_NEW_BLAST_MAX;
  }
  lvHitboxNewBlasts(prev, nPrev, havePrev, cur, nCur, isNew);
  for (i = 0; i < nCur && s_newBlastN < LV_NEW_BLAST_MAX; i++) {
    if (isNew[i]) {
      s_newBlast[s_newBlastN++] = cur[i];
    }
  }
}

/* The explosions of g_lv->shs, the present step, into cur, in the list's
   order, and whether each is new into isNew. None is new when the list is
   not the present step's own (a seek put playback on a snapshot and no
   step has been read since), or the step before it is not known. Returns
   how many explosions. */
static int lv_screenShellsNewFlags(LvHitBlastRec *cur, uint8_t *isNew) {
  int nCur = 0;
  bool havePrev;
  shells q;

  if (g_lv->shs == NULL) {
    return 0;
  }
  for (q = g_lv->shs; q != NULL && nCur < LV_NEW_BLAST_MAX; q = q->next) {
    if (lvHitboxIsBlastFrame(q->frame)) {
      cur[nCur].mx = q->mx;
      cur[nCur].my = q->my;
      cur[nCur].px = q->px;
      cur[nCur].py = q->py;
      cur[nCur].frame = q->frame;
      nCur++;
    }
  }
  havePrev = !s_blastPrevFull && s_shsMs != LV_SHS_NO_MS && s_shsMs == g_lv->timeRunning &&
             s_blastPrevMs != LV_SHS_NO_MS && s_blastPrevMs < s_shsMs;
  /* Kept so long that every one of them has ended: none is there. */
  lvHitboxNewBlasts(s_blastPrev,
                    (havePrev && s_shsMs - s_blastPrevMs > LV_SHS_BLAST_LIFE_MS) ? 0
                                                                               : s_blastPrevN,
                    havePrev, cur, nCur, isNew);
  return nCur;
}

/* The new explosions of g_lv->shs, the present step, into out (at most
   max). Returns how many. */
int lv_screenShellsNewBlasts(struct LvHitBlastRec *out, int max) {
  LvHitBlastRec cur[LV_NEW_BLAST_MAX];
  uint8_t isNew[LV_NEW_BLAST_MAX];
  int nCur, n = 0, i;

  if (out == NULL || max <= 0) {
    return 0;
  }
  nCur = lv_screenShellsNewFlags(cur, isNew);
  for (i = 0; i < nCur && n < max; i++) {
    if (isNew[i]) {
      out[n++] = cur[i];
    }
  }
  return n;
}

int lv_screenNewBlasts(const struct LvHitBlastRec **out) {
  if (out != NULL) {
    *out = s_newBlast;
  }
  return s_newBlastN;
}

/* An explosion place as the map's shell list takes it. */
static BYTE lv_lagMapOf(int32_t w) {
  return (BYTE) ((w < 0 ? 0 : w) >> 8);
}

static BYTE lv_lagPixelOf(int32_t w) {
  return (BYTE) (((w < 0 ? 0 : w) & 255) >> 4);
}

/* lv_shellOwnerLink sets curOwners only up to LV_SHELL_OWNER_MAX_SHELLS,
   and the copy back below reads all nCur of them. */
BOLO_STATIC_ASSERT(LV_LAG_SHELLS_MAX <= LV_SHELL_OWNER_MAX_SHELLS,
                   lv_lag_shells_fit_owner_link);

/* The id the next new shell is given (LvLagShell.id). */
static uint16_t s_lagShellIdNext;

/* Make what lv_shellOwnerLinkIds found about the shells before (ev) true
   in every frame of the history but the newest, which has it already. A
   shell is drawn from the present frame when its owner is the viewed
   player and from the old frame otherwise, so its owner must be the same
   in every frame: a shell whose owner is lost now has none in the old
   frames too, and two shells that went on as one share one id. */
static void lv_lagApplyShellIdEvents(const LvShellOwnerIdEvents *ev) {
  int n, i, k;
  if (ev->nMerge == 0 && ev->nLost == 0 && !ev->overflow) {
    return;
  }
  for (n = 1; n < s_lagRing.count; n++) {
    LvLagFrame *g = &s_lagRing.frames[(s_lagRing.newest - n + LV_LAG_FRAMES) % LV_LAG_FRAMES];
    for (i = 0; i < g->shellCount; i++) {
      LvLagShell *sh = &g->shells[i];
      if (ev->overflow) {
        /* More shells went on as one than the events hold: no shell of
           the newest frame has an owner, so none here has one either. */
        sh->owner = LV_SHELL_OWNER_NONE;
        continue;
      }
      for (k = 0; k < ev->nMerge; k++) {
        if (sh->id == ev->mergeFrom[k]) {
          sh->id = ev->mergeTo[k];
        }
      }
      for (k = 0; k < ev->nLost; k++) {
        if (sh->id == ev->lost[k]) {
          sh->owner = LV_SHELL_OWNER_NONE;
        }
      }
    }
  }
}

/* Give the shells of the newest frame f their owners and ids
   (lv_shell_owner.h), from the frame of the entry before it, and note
   which tanks fired. The lag view draws the chosen player's own shells
   at the present, as the player's own client drew them, and every other
   shell at the old time.

   This runs at every entry while the lag display preference is on, also
   with no view chosen: a shell's owner comes from its first record, so a
   shell in flight when the view is turned on must have been followed from
   its start. The matcher tests each shell only against the shells before
   with its own direction, which keeps that cheap. */
static void lv_lagFindShellOwners(LvLagFrame *f) {
  const LvLagFrame *prev = NULL;
  static LvShellOwnerIdEvents ev;
  LvShellPt prevPts[LV_LAG_SHELLS_MAX];
  int8_t prevOwners[LV_LAG_SHELLS_MAX];
  uint16_t prevIds[LV_LAG_SHELLS_MAX];
  LvShellPt curPts[LV_LAG_SHELLS_MAX];
  int8_t curOwners[LV_LAG_SHELLS_MAX];
  uint16_t curIds[LV_LAG_SHELLS_MAX];
  int curIdx[LV_LAG_SHELLS_MAX];
  LvGunTank guns[LV_SHELL_OWNER_MAX_TANKS];
  int nPrev = 0, nCur = 0, i;

  if (s_lagRing.count >= 2) {
    prev = &s_lagRing.frames[(s_lagRing.newest - 1 + LV_LAG_FRAMES) % LV_LAG_FRAMES];
    /* The entry before, or the one before a run of ticks that took no
       frame (s_lagSkipFirstMs). */
    const bool afterSnapshot = s_lagSkipped &&
                               s_lagSkipFirstMs == prev->ms + LV_LAG_ENTRY_MS &&
                               f->ms == s_lagSkipLastMs + LV_LAG_ENTRY_MS;
    if (prev->ms + LV_LAG_ENTRY_MS != f->ms && !afterSnapshot) {
      prev = NULL;
    }
  }
  memset(guns, 0, sizeof(guns));
  for (i = 0; i < LV_LAG_SLOTS && i < MAX_TANKS && i < LV_SHELL_OWNER_MAX_TANKS; i++) {
    LvLagTank *t = &f->tank[i];
    t->shells = g_lv->tankInv[i].shells;
    if (prev != NULL) {
      t->fired = (t->shells < prev->tank[i].shells);
      /* The drop and the shell's first record are in the same entry; the
         entry before is let in too, in case they are not. */
      guns[i].on = t->on;
      guns[i].wx = lv_lagWorld(t->mx, t->px);
      guns[i].wy = lv_lagWorld(t->my, t->py);
      guns[i].dir = (uint8_t) (t->frame & 15);
      guns[i].fired = t->fired || prev->tank[i].fired;
    }
  }
  for (i = 0; i < f->shellCount; i++) {
    if (lv_shellOwnerIsShellFrame(f->shells[i].frame)) {
      curPts[nCur].wx = lv_lagWorld(f->shells[i].mx, f->shells[i].px);
      curPts[nCur].wy = lv_lagWorld(f->shells[i].my, f->shells[i].py);
      curPts[nCur].dir = (uint8_t) (f->shells[i].frame - 9);
      curIdx[nCur++] = i;
    }
  }
  if (prev != NULL) {
    for (i = 0; i < prev->shellCount; i++) {
      if (lv_shellOwnerIsShellFrame(prev->shells[i].frame)) {
        prevPts[nPrev].wx = lv_lagWorld(prev->shells[i].mx, prev->shells[i].px);
        prevPts[nPrev].wy = lv_lagWorld(prev->shells[i].my, prev->shells[i].py);
        prevPts[nPrev].dir = (uint8_t) (prev->shells[i].frame - 9);
        prevIds[nPrev] = prev->shells[i].id;
        prevOwners[nPrev++] = prev->shells[i].owner;
      }
    }
  }
  lv_shellOwnerLinkIds(prevPts, prevOwners, prevIds, nPrev, prev != NULL, curPts, nCur, guns,
                       (prev != NULL) ? LV_SHELL_OWNER_MAX_TANKS : 0,
                       lv_screenHasTankStock() != 0, curOwners, curIds, &s_lagShellIdNext,
                       &ev, &s_lagOwnerStats);
  for (i = 0; i < nCur; i++) {
    f->shells[curIdx[i]].owner = curOwners[i];
    f->shells[curIdx[i]].id = curIds[i];
  }
  lv_lagApplyShellIdEvents(&ev);
  lv_lagEarlyBlastTick(f, prevPts, prevOwners, nPrev, curPts, nCur);
}

/* Note where the map draws everything at this entry, as the history's
   newest frame. */
static void lv_lagCaptureTick(void) {
  LvLagFrame *f = lv_lagRingPush(&s_lagRing, g_lv->timeRunning);
  LvHitBlastRec blast[LV_NEW_BLAST_MAX];
  uint8_t blastNew[LV_NEW_BLAST_MAX];
  int nBlast, iBlast = 0;
  shells q;
  int i;

  lv_playersLagCapture(f);
  for (i = 0; i < LV_LAG_SLOTS && i < MAX_TANKS; i++) {
    f->tank[i].alive = g_lv->gameViewHud[i].alive;
  }
  if (g_lv->pb != NULL) {
    BYTE count;
    BYTE total = g_lv->pb->numPills;
    if (total > LV_LAG_PILLS_MAX) {
      total = LV_LAG_PILLS_MAX;
    }
    f->pillCount = total;
    for (count = 0; count < total; count++) {
      const pillbox *p = &g_lv->pb->item[count];
      LvLagPill *lp = &f->pills[count];
      lp->x = p->x;
      lp->y = p->y;
      lp->owner = p->owner;
      lp->armour = p->armour;
      lp->inTank = (p->inTank != FALSE);
      lp->on = (g_lv->pb->active[count] != FALSE);
    }
  }
  if (g_lv->mp != NULL) {
    if (s_lagRing.count == 1) {
      /* The ring starts here, so there is no frame to find changes against. */
      memcpy(&s_lagMapPrev, g_lv->mp, sizeof(s_lagMapPrev));
    } else {
      lv_lagMapDiff(&s_lagMapPrev.mapItem[0][0], &g_lv->mp->mapItem[0][0], f);
    }
  }
  /* Which explosions are new at this step, as the map finds it: in the
     list's order, as the frame takes the shells. */
  nBlast = lv_screenShellsNewFlags(blast, blastNew);
  for (q = g_lv->shs; q != NULL && f->shellCount < LV_LAG_SHELLS_MAX; q = q->next) {
    LvLagShell *sh = &f->shells[f->shellCount++];
    sh->mx = q->mx;
    sh->my = q->my;
    sh->px = q->px;
    sh->py = q->py;
    sh->frame = q->frame;
    sh->owner = LV_SHELL_OWNER_NONE;
    sh->isNew = false;
    if (lvHitboxIsBlastFrame(q->frame) && iBlast < nBlast) {
      sh->isNew = blastNew[iBlast++] != 0;
    }
  }
  lv_lagFindShellOwners(f);
  lv_scEstimateTick(f);
}

/* TRUE while the chosen player is still the one in the slot. */
/* Note a join into slot at ms, from the load walk or from playback. */
static void lv_lagJoinRead(uint32_t ms, BYTE slot) {
  if (slot < LV_LAG_SLOTS && slot < MAX_TANKS) {
    (void) lv_lagTrackAdd(&s_lagJoins[slot], ms, 0, 0, TRUE);
  }
}

/* The join slot's player is in at the playhead: the index of the last join
   at or before it, or -1 when the slot has had none yet. */
static int lv_lagJoinAt(int slot) {
  if (g_lv == NULL || slot < 0 || slot >= LV_LAG_SLOTS) {
    return -1;
  }
  return lv_lagTrackIndexAt(&s_lagJoins[slot], g_lv->timeRunning);
}

/* --- Tanks turning in the 3D view -------------------------------------------
 * Each tank's direction changes (lv_turn_track.h), from the load walk for a
 * file and from playback for a feed, which has no walk. s_turnWalked says the
 * walk read the whole file. On a feed, s_turnKnownMs is how far playback has
 * read: the track is not used nearer that than LV_TURN_AHEAD_MS, where a
 * change still to come would alter the answer, and the chase draws those
 * tanks instead. */
#define LV_TURN_AHEAD_MS (LV_TURN_STEADY_MS + 200u)

static LvTurnTrack s_turnTracks[LV_TURN_SLOTS];
static LvTurnChase s_turnChase[LV_TURN_SLOTS];
static bool        s_turnWalked  = FALSE;
static uint32_t    s_turnKnownMs = 0;

static void lv_turnReset(void) {
  int i;
  for (i = 0; i < LV_TURN_SLOTS; i++) {
    lv_turnTrackClear(&s_turnTracks[i]);
  }
  memset(s_turnChase, 0, sizeof(s_turnChase));
  s_turnWalked  = FALSE;
  s_turnKnownMs = 0;
}

/* A log_PlayerLocation at ms. A tank on the map's edge is dead and waiting
   to come back, and one at row 0 is not on the map (lv_screenSceneFeed
   leaves both out). */
static void lv_turnReadLocation(uint32_t ms, BYTE slot, BYTE mx, BYTE my,
                                BYTE frame) {
  if (slot >= LV_TURN_SLOTS) {
    return;
  }
  if (mx == 0 || my == 0 || mx == 255 || my == 255) {
    (void) lv_turnTrackAdd(&s_turnTracks[slot], ms, LV_TURN_GONE);
  } else {
    (void) lv_turnTrackAdd(&s_turnTracks[slot], ms, (uint8_t)(frame & 0x0F));
  }
}

/* A player joined or left the slot at ms: the next direction is not a
   turn from the last one. */
static void lv_turnReadGone(uint32_t ms, BYTE slot) {
  if (slot < LV_TURN_SLOTS) {
    (void) lv_turnTrackAdd(&s_turnTracks[slot], ms, LV_TURN_GONE);
  }
}

/* The angle to draw slot's tank at, recorded as dir, at the playhead. */
static BYTE lv_turnDrawnAngle(BYTE slot, BYTE dir) {
  const uint32_t now = g_lv->timeRunning;
  LvTurnTrack *track;
  LvTurnChase *chase;
  float angle;
  if (slot >= LV_TURN_SLOTS) {
    return (BYTE)((dir & 0x0F) << 4);
  }
  track = &s_turnTracks[slot];
  chase = &s_turnChase[slot];
  if (!s_turnWalked && now > s_turnKnownMs) {
    s_turnKnownMs = now;
  }
  /* The track is used where every change that bears on the answer is in it
     and it agrees with the direction the tank is drawn at; with the lag view
     on, the tank is drawn where it was a round trip back, and the chase
     follows that. */
  if ((s_turnWalked || (uint64_t)now + LV_TURN_AHEAD_MS <= s_turnKnownMs) &&
      lv_turnTrackAngle(track, now, &angle) &&
      track->marks[lv_turnTrackIndexAt(track, now)].dir == (dir & 0x0F)) {
    lv_turnChaseSet(chase, now, angle);
  } else {
    angle = lv_turnChaseStep(chase, now, dir, lv_turnTrackRateAt(track, now));
  }
  return (BYTE)((int)lrintf(angle) & 0xFF);
}

static bool lv_lagViewPlayerHere(void) {
  if (s_lagViewSlot < 0 || s_lagViewSlot >= MAX_TANKS ||
      lv_playersIsInUse((BYTE) s_lagViewSlot) == FALSE) {
    return FALSE;
  }
  return lv_lagJoinAt(s_lagViewSlot) == s_lagViewJoin;
}

/* The chosen player's lag record at the playhead, or NULL when the view is
   off or its player has no record yet. */
static const LvLagRecord *lv_lagViewRecord(void) {
  if (g_lv == NULL || !s_lagFeature || !lv_lagViewPlayerHere()) {
    return NULL;
  }
  return lv_lagTrackAt(&s_lagTracks[s_lagViewSlot], g_lv->timeRunning);
}

/* The time the lag view takes as the present: the playhead, or in a run of
   ticks that took no frame (s_lagSkipFirstMs), the tick before the run. So
   the view draws there as at that tick, not the present. */
static uint32_t lv_lagNowMs(void) {
  if (s_lagSkipped && g_lv->timeRunning >= s_lagSkipFirstMs &&
      g_lv->timeRunning <= s_lagSkipLastMs && s_lagRing.count > 0 &&
      s_lagRing.frames[s_lagRing.newest].ms + LV_LAG_ENTRY_MS == s_lagSkipFirstMs) {
    return s_lagSkipFirstMs - LV_LAG_ENTRY_MS;
  }
  return g_lv->timeRunning;
}

/* The frame the lag view draws at the playhead, or NULL to draw the present:
   the view is off, its player has no record yet, or the history holds no
   frame that old. lgmFrame, when not NULL, takes the frame of the builders
   the server tests: it tests builders one entry less far back than tanks
   (shellLgmRewind), so that is a newer frame. The builders' hit boxes are
   drawn from it; the builders themselves are drawn from the pillboxes'
   frame (lv_lagViewMapFrame). It is NULL when the tanks' frame is. */
static const LvLagFrame *lv_lagViewFrame(uint32_t *behindMs, const LvLagFrame **lgmFrame) {
  const LvLagRecord *rec;
  uint32_t behind;
  const LvLagFrame *f;

  if (behindMs != NULL) {
    *behindMs = 0;
  }
  if (lgmFrame != NULL) {
    *lgmFrame = NULL;
  }
  rec = lv_lagViewRecord();
  if (rec == NULL) {
    return NULL;
  }
  behind = (uint32_t) rec->rewind * LV_LAG_ENTRY_MS;
  if (behindMs != NULL) {
    *behindMs = behind;
  }
  /* The newest frame must be the playhead's own: a frame noted before a
     seek is of another time. */
  f = lv_lagRingBack(&s_lagRing, lv_lagNowMs(), behind);
  if (f != NULL && lgmFrame != NULL) {
    /* Newer than f, so the ring has it whenever it has f. */
    uint32_t lgmBehind = (uint32_t) shellLgmRewind(rec->rewind) * LV_LAG_ENTRY_MS;
    *lgmFrame = lv_lagRingFind(&s_lagRing, lv_lagNowMs() - lgmBehind);
    if (*lgmFrame == NULL) {
      *lgmFrame = f;
    }
  }
  return f;
}

/* The frame the lag view draws the pillboxes, the builders and the map from
   at the playhead: the one that is the chosen player's round trip older than
   the playhead (lv_lagRttBackMs). NULL to draw them at the present: the view is
   off, its player has no record yet, or the history holds no frame that
   old. */
static const LvLagFrame *lv_lagViewMapFrame(void) {
  const LvLagRecord *rec = lv_lagViewRecord();
  if (rec == NULL) {
    return NULL;
  }
  return lv_lagRingBack(&s_lagRing, lv_lagNowMs(), lv_lagRttBackMs(rec->rttMs));
}

/* --- The notice when the lag view moves back ----------------------------
 * In forward play the frame the view draws its tanks and shells from can be
 * older than the one it drew at the step before: the player's rewind went up
 * (one entry more is 20 ms further back), or the view holds at the tick
 * before a run of snapshot steps (lv_lagNowMs) while the rewind changes. The
 * game window then says why for about a second (lv_imgui_lag_banner_at).
 *
 * Each step playback makes notes the frame drawn, the player's record and
 * the playhead. The next step compares with them only when it is the step
 * straight after (20 ms on), with the same player chosen, and made by play
 * or by a one-step forward seek (the "." key). The steps a longer seek
 * decodes, a step back (also a seek) and the view turned on or moved to
 * another player give no notice. */
/* The snapshot hold the view is in at the playhead, for the notice. */
static void lv_lagHoldNow(LvLagHold *h) {
  uint32_t nowMs = lv_lagNowMs();
  uint32_t from;
  int i;

  memset(h, 0, sizeof(*h));
  if (nowMs >= g_lv->timeRunning) {
    return;
  }
  h->on = TRUE;
  h->tickFrom = lv_screenServerTickAt(nowMs);
  h->tickTo = lv_screenServerTickAt(g_lv->timeRunning);
  /* The run starts at the first step with the held tick: the server writes
     the events of the tick before a snapshot as a block of their own. */
  from = nowMs;
  for (i = 0; i < 16 && from >= LV_LAG_ENTRY_MS; i++) {
    if (lv_screenServerTickAt(from - LV_LAG_ENTRY_MS) != h->tickFrom) {
      break;
    }
    from -= LV_LAG_ENTRY_MS;
  }
  h->ms = g_lv->timeRunning - from;
  h->gameMs = (h->tickTo > h->tickFrom) ? (h->tickTo - h->tickFrom) * 10u : 0u;
}

/* Note the step playback has just made, and make a notice when the view
   moved back. Called at the end of each tick that may take a history
   frame. */
static void lv_lagNoticeStep(void) {
  const bool play = (g_lv->fastForwarding == FALSE) || s_lagNoteOneStepSeek;
  const LvLagRecord *rec = lv_lagViewRecord();
  uint32_t behind = 0;
  const LvLagFrame *f = (rec != NULL) ? lv_lagViewFrame(&behind, NULL) : NULL;

  if (play && f != NULL && s_lagNoteHave &&
      g_lv->timeRunning == s_lagNotePlayMs + LV_LAG_ENTRY_MS &&
      s_lagNoteSlot == s_lagViewSlot && s_lagNoteJoin == s_lagViewJoin) {
    LvLagHold hold;
    LvLagNotice n;
    lv_lagHoldNow(&hold);
    lv_lagNoticeFor(&n, TRUE, TRUE, s_lagNoteFrameMs, f->ms,
                    s_lagNoteRecHave ? &s_lagNoteRec : NULL, rec, &hold);
    if (n.any) {
      n.atMs = g_lv->timeRunning;
      s_lagNotice = n;
      s_lagNoticeSerial++;
    }
  }
  /* Noted in a seek too, so a step after the seek compares with where the
     seek stopped. */
  s_lagNoteHave = (f != NULL);
  s_lagNotePlayMs = g_lv->timeRunning;
  s_lagNoteFrameMs = (f != NULL) ? f->ms : 0;
  s_lagNoteSlot = s_lagViewSlot;
  s_lagNoteJoin = s_lagViewJoin;
  s_lagNoteRecHave = (rec != NULL);
  if (rec != NULL) {
    s_lagNoteRec = *rec;
  }
}

uint32_t lv_screenLagNotice(LvLagNotice *out) {
  if (out != NULL) {
    *out = s_lagNotice;
  }
  return s_lagNoticeSerial;
}

/* Fill out with the pillboxes as the map draws them: those of the lag
   view's frame (lv_lagViewMapFrame) while it has one. out starts as a copy
   of the present pillboxes, so what a frame does not keep is the present's.
   Returns FALSE, and leaves out alone, when the present is drawn. */
static bool lv_lagViewPills(struct pillsObj *out) {
  const LvLagFrame *f;
  BYTE count;

  if (g_lv == NULL || g_lv->pb == NULL) {
    return FALSE;
  }
  f = lv_lagViewMapFrame();
  if (f == NULL) {
    return FALSE;
  }
  *out = *g_lv->pb;
  out->numPills = f->pillCount;
  for (count = 0; count < MAX_PILLS; count++) {
    if (count < f->pillCount) {
      const LvLagPill *lp = &f->pills[count];
      out->item[count].x = lp->x;
      out->item[count].y = lp->y;
      out->item[count].owner = lp->owner;
      out->item[count].armour = lp->armour;
      out->item[count].inTank = lp->inTank ? TRUE : FALSE;
      out->active[count] = lp->on ? TRUE : FALSE;
    } else {
      out->active[count] = FALSE;
    }
  }
  return TRUE;
}

/* Make s_lagMapDraw the map as the lag view draws it: the map at the lag
   view's frame (lv_lagViewMapFrame). Returns FALSE when the present map is
   drawn: there is no such frame, no square changed since it, or a newer
   frame had more changes than it keeps. */
static bool lv_lagViewMap(void) {
  const LvLagFrame *f;

  if (g_lv == NULL || g_lv->mp == NULL) {
    return FALSE;
  }
  f = lv_lagViewMapFrame();
  if (f == NULL || lv_lagMapChangesAfter(&s_lagRing, f) <= 0) {
    return FALSE;
  }
  memcpy(&s_lagMapDraw, g_lv->mp, sizeof(s_lagMapDraw));
  lv_lagMapUndo(&s_lagRing, f, &s_lagMapDraw.mapItem[0][0]);
  return TRUE;
}

bool lv_screenLagRecorded(void) {
  return s_lagAny;
}

void lv_screenSetLagFeature(int enabled) {
  s_lagFeature = enabled ? TRUE : FALSE;
  if (!s_lagFeature) {
    /* No view stays on, and no old frame is drawn if it is turned on again. */
    s_lagViewSlot = -1;
    s_lagViewJoin = -1;
    lv_lagRingClear(&s_lagRing);
  }
}

int lv_screenGetLagFeature(void) { return s_lagFeature ? 1 : 0; }

bool lv_screenTankShownAlive(int slot) {
  const LvLagFrame *f;
  if (g_lv == NULL || slot < 0 || slot >= MAX_TANKS) {
    return FALSE;
  }
  /* The lag view draws every tank but the chosen player's from its frame
     (lv_playersSetLagFrame), so the hit box goes by that time too. */
  f = lv_lagViewFrame(NULL, NULL);
  if (f != NULL && slot != s_lagViewSlot && slot < LV_LAG_SLOTS) {
    return f->tank[slot].alive;
  }
  return g_lv->gameViewHud[slot].alive;
}

bool lv_screenLagShown(void) {
  return s_lagFeature && s_lagAny;
}

bool lv_screenPlayerLagNow(int slot, int *rttMs, int *behindMs) {
  const LvLagRecord *rec;

  if (g_lv == NULL || slot < 0 || slot >= LV_LAG_SLOTS) {
    return FALSE;
  }
  rec = lv_lagTrackAt(&s_lagTracks[slot], g_lv->timeRunning);
  if (rec == NULL) {
    return FALSE;
  }
  if (rttMs != NULL) *rttMs = rec->rttMs;
  if (behindMs != NULL) *behindMs = (int) rec->rewind * LV_LAG_ENTRY_MS;
  return TRUE;
}

void lv_screenPlayerLagSnapshot(int slot, LvPlayerLag *out) {
  uint32_t known;

  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  out->graphMax = 1.0f;
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return;
  }
  out->recorded = lv_screenLagShown();
  if (!out->recorded) {
    return;
  }
  out->has = lv_screenPlayerLagNow(slot, &out->rttMs, &out->behindMs);
  if (!out->has) {
    return;
  }
  out->bot = (lv_playersIsBot((BYTE) slot) != FALSE);
  /* The graph has the playhead in its middle. A loaded file's load walk
     read every record, so the time after the playhead is known to the end
     of the file. A live feed's records are read as playback reaches them,
     so its graph is empty after the playhead. */
  known = g_lv->timeRunning;
  if (!lv_screenSpecIsLiveMode() && g_lv->totalTimeMs > known) {
    known = g_lv->totalTimeMs;
  }
  lv_lagGraphFill(out, &s_lagTracks[slot], g_lv->timeRunning, known);
}

void lv_screenLagViewSet(int slot) {
  if (g_lv == NULL || !s_lagFeature || slot < 0 || slot >= MAX_TANKS || slot >= LV_LAG_SLOTS ||
      lv_playersIsInUse((BYTE) slot) == FALSE) {
    s_lagViewSlot = -1;
    s_lagViewJoin = -1;
    return;
  }
  s_lagViewSlot = slot;
  s_lagViewJoin = lv_lagJoinAt(slot);
  /* The view turned on or moved: the next step is no step of this view. */
  s_lagNoteHave = FALSE;
}

int lv_screenLagViewSlot(void) {
  /* A view whose player is no longer in the slot is turned off here, which
     the panels call between decoder steps: a seek empties and refills the
     slots on its way, and that must not count. */
  if (s_lagViewSlot >= 0 && !lv_lagViewPlayerHere()) {
    s_lagViewSlot = -1;
    s_lagViewJoin = -1;
  }
  return s_lagViewSlot;
}

bool lv_screenLagViewStatus(char *name, size_t nameSize, int *behindMs, bool *drawn) {
  uint32_t behind = 0;
  const LvLagFrame *f;

  if (lv_screenLagViewSlot() < 0) {
    return FALSE;
  }
  f = lv_lagViewFrame(&behind, NULL);
  if (name != NULL && nameSize > 0) {
    /* The name the player has now, so a rename shows at once. */
    name[0] = '\0';
    lv_playersGetPlayerName((BYTE) s_lagViewSlot, name, nameSize);
  }
  if (behindMs != NULL) *behindMs = (int) behind;
  if (drawn != NULL) *drawn = (f != NULL);
  return TRUE;
}

/* The lobby settings the recording carries, as the raw log_GameSettings
 * payload (layout in docs/replay-format.md). Length 0 means no settings,
 * which is every log written before the event existed. Held as raw bytes
 * because the payload is append-only: the reader that draws it takes the
 * fields it knows and ignores anything past them. */
static BYTE s_gameSettings[LV_GAME_SETTINGS_MAX];
static int  s_gameSettingsLen = 0;
/* Set once the load-time walk has read the whole file. What it leaves in the
 * store is the last settings event the file holds, which is the settings the
 * round was played under — no such event is written after the round starts.
 * A live feed gets no walk, so this stays FALSE there. */
static bool s_gameSettingsWalked = FALSE;

/* Keep payload as the current settings. A zero length clears the store. */
static void lv_screenStoreGameSettings(const BYTE *payload, int len) {
  if (payload == NULL || len <= 0) {
    s_gameSettingsLen = 0;
    return;
  }
  if (len > LV_GAME_SETTINGS_MAX) {
    len = LV_GAME_SETTINGS_MAX;
  }
  memcpy(s_gameSettings, payload, (size_t)len);
  s_gameSettingsLen = len;
}

/* A settings event the decoder passed. On a live feed this is the only way
 * the settings arrive. On a loaded file the walk has already read the whole
 * stream, so an event the playhead crosses is an older one it has seen and
 * discarded — replaying it would put the lobby's opening settings back in
 * place of the round's. */
static void lv_screenPlaybackGameSettings(const BYTE *payload, int len) {
  if (s_gameSettingsWalked) {
    return;
  }
  lv_screenStoreGameSettings(payload, len);
}

/* Take the map name a log_MapName event carries. The header's name is the map
 * that was loaded when the log opened; a log that opened in the lobby was
 * started before the host chose the round's map, so the event is the one to
 * show. Cut to the field the way the name is cut everywhere else. */
/* TRUE once the load walk has read a log_MapName record. The name the lobby
 * text gives is then not needed: it is only the fallback for older logs. */
static bool s_mapNameRecord = FALSE;

static void lv_screenStoreMapName(const BYTE *name, int len) {
  if (len < 0) {
    len = 0;
  }
  if (len > (int)sizeof(g_lv->mapName) - 1) {
    len = (int)sizeof(g_lv->mapName) - 1;
  }
  if (len > 0) {
    memcpy(g_lv->mapName, name, (size_t)len);
  }
  g_lv->mapName[len] = '\0';
}

int lv_screenGetGameSettings(BYTE *out, int maxLen) {
  int len = s_gameSettingsLen;

  if (out == NULL || len <= 0) {
    return 0;
  }
  if (len > maxLen) {
    len = maxLen;
  }
  memcpy(out, s_gameSettings, (size_t)len);
  return len;
}

/* Accessor functions for sounddist.c (replaces extern globals) */
BYTE lv_screenGetXOffset(void) { return g_lv->xOffset; }
BYTE lv_screenGetYOffset(void) { return g_lv->yOffset; }
bool lv_screenGetFastForwarding(void) { return g_lv->fastForwarding; }
uint32_t lv_screenGetTimeRunning(void) { return g_lv->timeRunning; }

/* The one place the camera is brought back into range; every write to
 * xOffset/yOffset that is not already clamped ends here.
 *
 * The tile fetch in lv_screenUpdateView casts column and row to a BYTE, so a
 * view whose left edge plus width passes 255 wraps round and draws column 0
 * beside column 255: the map's two mined borders appear back to back in the
 * middle of the screen. The whole-tile offset is held in
 * [0, 255 - screenSize], the same range the pan, follow and zoom paths clamp
 * to, and the sub-pixel pan is zeroed on an edge that moved so nothing bleeds
 * past the last rendered tile. A size of 0 (a decoder whose host has not
 * sized it yet) leaves the full 0..255 range. */
static void lv_screenClampOffsets(void) {
  int maxOffX = 255 - lv_screenGetSizeX();
  int maxOffY = 255 - lv_screenGetSizeY();
  if (maxOffX < 0) maxOffX = 0;
  if (maxOffY < 0) maxOffY = 0;
  if (g_lv->xOffset > maxOffX) {
    g_lv->xOffset = (BYTE)maxOffX;
    g_lv->subPxX = 0;
  }
  if (g_lv->yOffset > maxOffY) {
    g_lv->yOffset = (BYTE)maxOffY;
    g_lv->subPxY = 0;
  }
}

/* The first view of a log (lv_first_view.h). Set by each load and cleared
 * when the host has placed the view, or when anything else has: a pan, a
 * zoom, a jump to a place. So the host places the view once for a load and
 * never takes it from the user. s_firstViewAsked counts the frames the host
 * has asked in: the first is passed over, so the sidebars are in place. */
static bool s_firstViewPending = FALSE;
static int  s_firstViewAsked = 0;

void lv_screenFirstViewCancel(void) {
  s_firstViewPending = FALSE;
}

int lv_screenFirstViewDue(void) {
  if (s_firstViewPending == FALSE) {
    return 0;
  }
  if (s_firstViewAsked < 1) {
    s_firstViewAsked++;
    return 0;
  }
  return 1;
}

/* The box round everything on the map that is not deep sea: the terrain,
 * and each pillbox (but one a tank carries), base and start. Returns 0, and
 * sets nothing, when there is nothing: the lobby before a round, or a map
 * that is all sea with nothing on it. */
int lv_screenLandBox(int *x0, int *y0, int *x1, int *y1) {
  LvLandBox box;
  BYTE count, n;

  if (g_lv == NULL || g_lv->logLoaded == FALSE || g_lv->mp == NULL) {
    return 0;
  }
  lvLandBoxClear(&box);
  lvLandBoxAddTerrain(&box, (const unsigned char *) &(g_lv->mp->mapItem[0][0]), DEEP_SEA);
  n = lv_pillsGetNumPills(&g_lv->pb);
  for (count = 1; count <= n; count++) {
    pillbox p;
    memset(&p, 0, sizeof(p));
    lv_pillsGetPill(&g_lv->pb, &p, count);
    if (p.inTank == FALSE) {
      lvLandBoxAdd(&box, p.x, p.y);
    }
  }
  n = lv_basesGetNumBases(&g_lv->bs);
  for (count = 1; count <= n; count++) {
    base b;
    memset(&b, 0, sizeof(b));
    lv_basesGetBase(&g_lv->bs, &b, count);
    lvLandBoxAdd(&box, b.x, b.y);
  }
  n = lv_startsGetNumStarts(&g_lv->ss);
  for (count = 1; count <= n; count++) {
    start st;
    memset(&st, 0, sizeof(st));
    lv_startsGetStartStruct(&g_lv->ss, &st, count);
    lvLandBoxAdd(&box, st.x, st.y);
  }
  if (!box.has) {
    return 0;
  }
  if (x0 != NULL) *x0 = box.x0;
  if (y0 != NULL) *y0 = box.y0;
  if (x1 != NULL) *x1 = box.x1;
  if (y1 != NULL) *y1 = box.y1;
  return 1;
}

/* Decode a log_RuleSet payload from its two index bytes, its blob's length
 * byte and the blob. TRUE, with *index and *value set, only for a length of
 * eight, an index this build has a rule for and a finite value: the record
 * comes from a file anyone could have written, and nothing else in one is a
 * rule change. The value is an IEEE-754 double, most significant byte first. */
static bool lv_ruleSetDecode(BYTE idxHi, BYTE idxLo, BYTE len, const BYTE *blob,
                             int *index, double *value) {
  int      rule = ((int)idxHi << 8) | (int)idxLo;
  uint64_t bits = 0;
  double   v;
  int      i;

  if (len != 8 || rule >= SIM_RULE_COUNT) {
    return FALSE;
  }
  for (i = 0; i < 8; i++) {
    bits = (bits << 8) | (uint64_t)blob[i];
  }
  memcpy(&v, &bits, sizeof(v));
  if (!isfinite(v)) {
    return FALSE;
  }
  *index = rule;
  *value = v;
  return TRUE;
}

/* Add a change to the recording's list. unlessPresent is what playback
 * passes: when the list already holds a change to the same rule at the same
 * time, no second entry is added. On a loaded file the load walk collected the
 * change first, and on a live feed a seek back replays changes already added.
 *
 * One entry at that time takes this value. That is how a live feed, which
 * collects as playback reads, ends a tick that changed a rule twice on the
 * value the tick ended with, which is the answer lv_screenRuleValueAt gives a
 * loaded file. More than one entry at that time can only be the walk's, which
 * already holds each of the tick's values in file order, so it is left as it
 * is.
 *
 * A full list keeps what it has and sets the truncated flag, with one
 * warning. */
static void lv_ruleChangeAppend(uint32_t ms, int index, double value,
                                bool unlessPresent) {
  int i;

  if (unlessPresent) {
    int found   = -1;
    int matches = 0;
    for (i = 0; i < g_lv->ruleChangeCount; i++) {
      if (g_lv->ruleChanges[i].ms == ms && g_lv->ruleChanges[i].index == index) {
        found = i;
        matches++;
      }
    }
    if (matches == 1) {
      g_lv->ruleChanges[found].value = value;
    }
    if (matches > 0) {
      return;
    }
  }
  if (g_lv->ruleChangeCount >= LV_RULE_CHANGES_MAX) {
    if (!g_lv->ruleChangesTruncated) {
      WB_LOG_WARN(WB_LOG_CAT_LOGVIEWER,
                  "recording has more than %d rule changes; the rest are not "
                  "shown", LV_RULE_CHANGES_MAX);
    }
    g_lv->ruleChangesTruncated = TRUE;
    return;
  }
  g_lv->ruleChanges[g_lv->ruleChangeCount].ms    = ms;
  g_lv->ruleChanges[g_lv->ruleChangeCount].index = index;
  g_lv->ruleChanges[g_lv->ruleChangeCount].value = value;
  g_lv->ruleChangeCount++;
}

static void lv_ruleChangesClear(void) {
  g_lv->ruleChangeCount      = 0;
  g_lv->ruleChangesTruncated = FALSE;
}

/* The value of a rule the recording never set. A recording holds only the
 * rules a script set or changed, so a rule it does not hold played the
 * classic value of the build that wrote it. lgm_blast_shape is the one rule
 * whose classic value changed: releases before 2.2.2 played 0 (the circle of
 * 128) and later ones 2 (the circle of 144), so for a recording loaded from a
 * file or from memory it comes from the version in the header
 * (simRulesLgmBlastShapeForVersion). A version of 0.0.0 says nothing.
 *
 * A live feed (lv_screenLoadFromStream, source LV_LOG_SOURCE_NONE) takes
 * this build's classic value, not a value from a version. The feed does not
 * get the server's version: the join accept carries none, and the version in
 * the feed's header is this build's own (lv_screenLoadFromStream). The join
 * check makes the server's version equal to this build's, but a build from
 * main and a released build can both say 2.2.1, so the version cannot tell
 * the shape. In the usual case the server runs the same code as the
 * spectator, so this build's classic value is the shape it plays. With no
 * recording open the answer is this build's classic value too. The game
 * info panel's "Classic" column reads it. */
double lv_screenRuleUnsetValue(int index) {
  if (index == SIM_RULE_lgm_blast_shape && g_lv != NULL &&
      g_lv->logLoaded == TRUE &&
      lv_blocksGetSource(NULL, NULL, NULL) != LV_LOG_SOURCE_NONE &&
      (g_lv->versionMajor != 0 || g_lv->versionMinor != 0 ||
       g_lv->versionRevision != 0)) {
    return (double) simRulesLgmBlastShapeForVersion(g_lv->versionMajor,
                                                    g_lv->versionMinor,
                                                    g_lv->versionRevision);
  }
  return simRulesClassicValue(index);
}

double lv_screenRuleValueAt(int index, uint32_t ms) {
  const LvRuleChange *c;
  bool                found  = FALSE;
  uint32_t            bestMs = 0;
  double              best   = 0.0;
  int                 i;

  if (index < 0 || index >= SIM_RULE_COUNT || g_lv == NULL) {
    return simRulesClassicValue(index);
  }
  /* The last change at or before ms. Two changes to one rule at the same
     time are one tick's, and the later in the file is the value the tick
     ended on. */
  for (i = 0; i < g_lv->ruleChangeCount; i++) {
    c = &g_lv->ruleChanges[i];
    if (c->index == index && c->ms <= ms && (found == FALSE || c->ms >= bestMs)) {
      found  = TRUE;
      bestMs = c->ms;
      best   = c->value;
    }
  }
  if (found == TRUE) {
    return best;
  }
  for (i = 0; i < g_lv->scripts.ruleCount && i < SIM_RULE_COUNT; i++) {
    if (g_lv->scripts.rules[i].index == index) {
      return g_lv->scripts.rules[i].value;
    }
  }
  return lv_screenRuleUnsetValue(index);
}

/* The table of the times each builder was away, further down. */
static void lv_builderTripsReset(void);

/* A rule's value as a whole number in [lo, hi]. The comparison is written so
 * a NaN lands on lo. */
static int lv_rulesClampInt(double v, int lo, int hi) {
  if (!(v >= (double)lo)) {
    return lo;
  }
  if (v > (double)hi) {
    return hi;
  }
  return (int)v;
}

/* A rule's value held inside the rule's own range (simRulesRuleRange). The
 * game refuses a value outside it, but a recording is a file and can hold
 * anything. A NaN is handed back as it is, for the caller to answer. */
static double lv_rulesClampToRange(int rule, double v) {
  SimRuleRange range;

  if (!simRulesRuleRange(rule, &range)) {
    return v;
  }
  if (v < range.lo) {
    return range.lo;
  }
  if (range.hasHi && v > range.hi) {
    return range.hi;
  }
  return v;
}

/* Fill g_lv->rules with every rule's value at the playhead. Run wherever the
 * playhead moves without passing each record in between: at the end of a
 * load, after a snapshot restore and at the end of a seek. Playback passing
 * a log_RuleSet runs it from that record's case. */
static void lv_rulesRefresh(void) {
  uint32_t t = g_lv->timeRunning;

  g_lv->rules.tankFullShells = (BYTE)lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_tank_full_shells, t), 0, 255);
  g_lv->rules.tankFullMines  = (BYTE)lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_tank_full_mines, t), 0, 255);
  g_lv->rules.tankFullArmour = (BYTE)lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_tank_full_armour, t), 0, 255);
  g_lv->rules.tankFullTrees  = (BYTE)lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_tank_full_trees, t), 0, 255);
  g_lv->rules.baseFullShells = (BYTE)lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_base_full_shells, t), 0, 255);
  g_lv->rules.baseFullMines  = (BYTE)lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_base_full_mines, t), 0, 255);
  g_lv->rules.baseFullArmour = (BYTE)lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_base_full_armour, t), 0, 255);
  g_lv->rules.pillMaxArmour  = lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_pill_max_armour, t), 1, 255);
  /* The ranges sim_rules.c holds them to. */
  g_lv->rules.tankHitRadius  = lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_tank_hit_radius, t), 1, 255);
  g_lv->rules.pillRange      = lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_pill_range, t), 0, 65535);
  /* The engine plays a value outside the three shapes as shape 0, the
     half-square circle of 128 (lgmBlastOpenGroundCatches), and not as the
     classic shape, so the viewer does too. A NaN is outside them. */
  {
    double shape = lv_screenRuleValueAt(SIM_RULE_lgm_blast_shape, t);
    g_lv->rules.lgmBlastShape =
        (shape >= LGM_BLAST_SHAPE_HALF_SQUARE && shape <= LGM_BLAST_SHAPE_MAC_AREA)
            ? (int)shape : LGM_BLAST_SHAPE_HALF_SQUARE;
  }
  g_lv->rules.baseStatusRange = lv_rulesClampInt(
      lv_screenRuleValueAt(SIM_RULE_base_status_range, t), 0, 65535);
  /* The tank's hit zone: the circle, or the square of games from before it
     (1.91 and earlier), from the header's version and whether the file has
     rule records. */
  g_lv->rules.tankHitZone    = lvHitboxTankZoneFor(
      g_lv->versionMajor, g_lv->versionMinor, g_lv->versionRevision,
      g_lv->ruleChangeCount > 0);
}

int lv_screenGetRuleChanges(const LvRuleChange **out) {
  if (out != NULL) {
    *out = (g_lv != NULL) ? g_lv->ruleChanges : NULL;
  }
  return (g_lv != NULL) ? g_lv->ruleChangeCount : 0;
}

const LvScripts *lv_screenGetScripts(void) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return NULL;
  }
  return &g_lv->scripts;
}

/* --- Smart pings ----------------------------------------------------
 * Every log_Ping the decoder has read, kept by its time on the playback
 * clock (lv_ping_view.h). What is on the map is the pings sent in the
 * PING_DISPLAY_MS before the clock's time now, so a ping lasts the same five
 * seconds of game time however fast the round is played back, a rewind takes
 * the later ones off the map without a reset, and a jump into the middle of
 * one shows it at the age it has there.
 *
 * The decoder reads the same record again after every seek, and the pass
 * that lists the whole log's events reads them all once at the load. The
 * store keeps a ping once (LV_PING_SAME_MS), so after that pass it holds
 * every ping of a log file and a seek to any time has the pings of that
 * time. A live feed has the pings it has decoded so far.
 *
 * With the view of all teams every team's pings show. With one player's
 * view, the pings that player was sent (lvPingSeen). */

/* The kinds lv_ping_view.h counts are the game's. */
typedef char lv_ping_kinds_match[(LV_PING_KINDS == PING_KIND_COUNT) ? 1 : -1];

static LvPingStore s_pingStore;

/* Drop every stored ping. A new log restarts the playback clock at zero, so
   the previous log's pings would come back over a replay they were never
   part of. Called from lv_screenSetup, which every load path runs through,
   and when a live feed starts a new round. */
static void lv_pingReset(void) {
  lvPingStoreClear(&s_pingStore);
}

static void lv_pingAdd(BYTE sender, BYTE kind, uint16_t wx, uint16_t wy) {
  (void) lvPingStoreAdd(&s_pingStore, g_lv->timeRunning, sender, kind, wx, wy);
}

/* Is a stored ping one the view shows: any, for the view of all teams; for
   one player's view, a ping the game sent that player. The alliances and
   lobby teams are the ones of the playback's time now, which is within five
   seconds of the ping. */
static bool lv_pingInView(const LvPingRec *p) {
  BYTE viewer;
  BYTE senderTeam = 0, viewerTeam = 0;
  if (lv_playersHasPerspective() == FALSE) return TRUE;
  viewer = lv_playersGetSelf();
  if (!lv_screenGetSlotTeam(p->sender, &senderTeam)) senderTeam = 0;
  if (!lv_screenGetSlotTeam(viewer, &viewerTeam)) viewerTeam = 0;
  return lvPingSeen(true, (int) p->sender, (int) viewer,
                    lv_playersIsAllie(p->sender, viewer) == TRUE,
                    (int) senderTeam, (int) viewerTeam)
             ? TRUE : FALSE;
}

/* The pings that are on the map now, for the view in use, in one pass over
 * the store. out gets at most max of them (and never more than
 * LV_PING_SHOWN_MAX), the oldest first, so drawing in order puts the newest
 * on top. When more are on the map, the newest are the ones given. The
 * return is the number written. `sender` is the slot that sent each one,
 * which is how the drawer names the marker. */
int lv_screenGetPings(LvPingShown *out, int max) {
  LvPingShown ring[LV_PING_SHOWN_MAX];
  int first = 0, n, i, inView = 0, start, count;
  if (out == NULL || max <= 0) return 0;
  if (max > LV_PING_SHOWN_MAX) max = LV_PING_SHOWN_MAX;
  n = lvPingStoreShown(&s_pingStore, g_lv->timeRunning, (uint32_t)PING_DISPLAY_MS, &first);
  for (i = 0; i < n; i++) {
    const LvPingRec *p = &s_pingStore.rec[first + i];
    LvPingShown     *r;
    if (!lv_pingInView(p)) continue;
    /* A ring of the last `max` in view: a newer one takes the oldest's place. */
    r = &ring[inView % max];
    r->sender = p->sender;
    r->kind   = p->kind;
    r->worldX = p->worldX;
    r->worldY = p->worldY;
    r->ageMs  = g_lv->timeRunning - p->timeMs;
    inView++;
  }
  count = (inView < max) ? inView : max;
  start = (inView > max) ? inView % max : 0;
  for (i = 0; i < count; i++) {
    out[i] = ring[(start + i) % max];
  }
  return count;
}

/* Store a slot's tank stocks. The recording is the only source: the four
 * values arrive either on the end of a snapshot's player block or in a
 * log_TankSetStock record. All zeros is what a slot gets when the recording
 * carries neither — a file written before the stocks were recorded, or a slot
 * not in use — and the status panel then draws empty bars rather than a
 * guessed number. */
static bool lvTankStockSeen = FALSE;

/* A slot the recording gives no stocks for: all zeros, and it does not count
 * as the recording holding stocks. */
static void lv_screenClearTankStock(BYTE slot) {
  if (slot >= MAX_TANKS) return;
  memset(&g_lv->tankInv[slot], 0, sizeof(g_lv->tankInv[slot]));
}

static void lv_screenSetTankStock(BYTE slot, BYTE shells, BYTE mines, BYTE armour, BYTE trees) {
  if (slot >= MAX_TANKS) return;
  /* The recording holds tank stocks: the Tank panel says so when it does
   * not, rather than show four empty gauges with no reason. */
  lvTankStockSeen = TRUE;
  g_lv->tankInv[slot].shells = shells;
  g_lv->tankInv[slot].mines  = mines;
  g_lv->tankInv[slot].armour = armour;
  g_lv->tankInv[slot].trees  = trees;
  g_lv->tankInv[slot].stated = TRUE;
}

int lv_screenHasTankStock(void) { return lvTankStockSeen ? 1 : 0; }

/* Store a slot's modifier set. A log_TankSetModifiers record replaces the whole
 * set, as the op that wrote it did. Nothing draws these yet. */
static void lv_screenSetTankModifiers(BYTE slot, const BYTE *mods, uint16_t speed) {
  if (slot >= MAX_TANKS) return;
  g_lv->tankMods[slot].speed  = speed;
  g_lv->tankMods[slot].accel  = mods[1];
  g_lv->tankMods[slot].turn   = mods[2];
  g_lv->tankMods[slot].reload = mods[3];
  g_lv->tankMods[slot].dealt  = mods[4];
  g_lv->tankMods[slot].taken  = mods[5];
}

// Some prototypes to cleanup and document

bool logIsEOF();

int logReadBytes(BYTE *buff, int len);

void lv_updateItem(BYTE itemType, BYTE itemNumber, BYTE owner, BYTE x, BYTE y, BYTE armour, BYTE shells, BYTE mines, bool inTank);

bool lv_processSnapshot();
bool lv_logLoad(char *fileName, int memoryBufferSize);
void lv_frontEndSetGameInformation(bool clear, BYTE versionMajor, BYTE versionMinor, BYTE versionRevision, char *mapName, BYTE gameType, bool hiddenMines, BYTE aiType, int32_t startDelay, int32_t timeLimit, BYTE *wbnKey, int32_t startTime);
void lv_startOfLog();
void lv_windowRemoveEvents();
void lv_windowEventsRewound(void);

/* The map and the pillboxes lv_screenCalcSquare makes the view from while
   lv_screenUpdateView makes it for the lag view: drawing copies as the
   chosen player's screen had them (lv_lagViewMap, lv_lagViewPills). NULL
   the rest of the time, for the present ones. */
static map       *s_viewMp = NULL;
static pillboxes *s_viewPb = NULL;

/* Moved on by a load and by every change to the squares, the pillboxes or the
   bases made other than by playback or a seek, so the 3D view's feed works its
   squares out again (lv_screenSceneFeed). */
static uint32_t s_sceneLandEdits = 0;

/*********************************************************
*NAME:          lv_screenCalcSquare
*AUTHOR:        John Morrison
*CREATION DATE: 29/10/98
*LAST MODIFIED:  1/11/99
*PURPOSE:
*  Calculates the terrain type for a given location
*
*ARGUMENTS:
*  xValue - The x co-ordinate
*  yValue - The y co-ordinate
*********************************************************/
static BYTE lv_screenCalcSquareMine(BYTE xValue, BYTE yValue, bool *mineOut);
static BYTE lv_screenCalcGround(BYTE xValue, BYTE yValue, bool *mineOut);

BYTE lv_screenCalcSquare(BYTE xValue, BYTE yValue, BYTE scrX, BYTE scrY) {
/* Stride is sizeX+1 (not sizeX) because the screen buffer carries a
 * one-tile margin column/row beyond the visible viewport, used by the
 * sub-tile-scrolling blit to avoid the trailing-edge bleed. */
  int a = (scrY*(lv_screenGetSizeX()+1))+scrX ;
  bool mine = FALSE;
  BYTE returnValue = lv_screenCalcSquareMine(xValue, yValue, &mine);

  *((*g_lv->mineView).mineItem+a) = mine;
  return returnValue;
}

/* The tile the ground of a square shows with any pillbox or base on it left
 * out, and in *mineOut whether a mine shows on it: what
 * lv_screenCalcSquareMine gives a square with neither on it. */
static BYTE lv_screenCalcGround(BYTE xValue, BYTE yValue, bool *mineOut) {
  BYTE returnValue; /* Value to return */
  BYTE currentPos;
  BYTE aboveLeft;
  BYTE above;
  BYTE aboveRight;
  BYTE leftPos;
  BYTE rightPos;
  BYTE belowLeft;
  BYTE below;
  BYTE belowRight;
  /* The map the view is made from: the lag view's drawing copy while
     lv_screenUpdateView has it, else the present. */
  map *mp = (s_viewMp != NULL) ? s_viewMp : &g_lv->mp;

  *mineOut = FALSE;
  currentPos = lv_mapGetPos(mp,xValue,yValue);
  if (lv_mapIsMine(mp, xValue, yValue) == TRUE) {
    *mineOut = TRUE;
    if (currentPos != DEEP_SEA) {
      currentPos = currentPos - MINE_SUBTRACT;
    }
  }

  if (lv_basesExistPos(&g_lv->bs, (BYTE) (xValue-1), (BYTE) (yValue-1)) == TRUE) {
    aboveLeft = ROAD;
  } else {
    aboveLeft = lv_mapGetPos(mp,(BYTE) (xValue-1),(BYTE) (yValue-1));
    if (aboveLeft >= MINE_START && aboveLeft <= MINE_END) {
      aboveLeft = aboveLeft - MINE_SUBTRACT;
    }
  }

  if (lv_basesExistPos(&g_lv->bs, xValue, (BYTE) (yValue-1)) == TRUE) {
    above = ROAD;
  } else {
    above = lv_mapGetPos(mp,xValue,(BYTE) (yValue-1));
    if (above >= MINE_START && above <= MINE_END) {
      above = above - MINE_SUBTRACT;
    }
  }

  if (lv_basesExistPos(&g_lv->bs, (BYTE) (xValue+1), (BYTE) (yValue-1)) == TRUE) {
    aboveRight = ROAD;
  } else {
    aboveRight = lv_mapGetPos(mp,(BYTE) (xValue+1),(BYTE) (yValue-1));
    if (aboveRight >= MINE_START && aboveRight <= MINE_END) {
      aboveRight = aboveRight - MINE_SUBTRACT;
    }
  }

  if (lv_basesExistPos(&g_lv->bs, (BYTE) (xValue-1), yValue) == TRUE) {
    leftPos = ROAD;
  } else {
    leftPos = lv_mapGetPos(mp,(BYTE) (xValue-1),yValue);
    if (leftPos >= MINE_START && leftPos <= MINE_END) {
      leftPos = leftPos - MINE_SUBTRACT;
    }
  }

  if (lv_basesExistPos(&g_lv->bs, (BYTE) (xValue+1), yValue) == TRUE) {
    rightPos = ROAD;
  } else {
    rightPos = lv_mapGetPos(mp,(BYTE) (xValue+1),yValue);
    if (rightPos >= MINE_START && rightPos <= MINE_END) {
      rightPos = rightPos - MINE_SUBTRACT;
    }
  }

  if (lv_basesExistPos(&g_lv->bs, (BYTE) (xValue-1), (BYTE) (yValue+1)) == TRUE) {
    belowLeft = ROAD;
  } else {
    belowLeft = lv_mapGetPos(mp,(BYTE) (xValue-1),(BYTE) (yValue+1));
    if (belowLeft >= MINE_START && belowLeft <= MINE_END) {
      belowLeft = belowLeft - MINE_SUBTRACT;
    }
  }


  if (lv_basesExistPos(&g_lv->bs, xValue, (BYTE) (yValue+1)) == TRUE) {
    below = ROAD;
  } else {
    below = lv_mapGetPos(mp,xValue,(BYTE) (yValue+1));
    if (below >= MINE_START && below <= MINE_END) {
      below = below - MINE_SUBTRACT;
    }
  }

  if (lv_basesExistPos(&g_lv->bs, (BYTE) (xValue+1), (BYTE) (yValue+1)) == TRUE) {
    belowRight = ROAD;
  } else {
    belowRight = lv_mapGetPos(mp,(BYTE) (xValue+1),(BYTE) (yValue+1));
    if (belowRight >= MINE_START && belowRight <= MINE_END) {
      belowRight = belowRight - MINE_SUBTRACT;
    }
  }

  switch (currentPos) {
  case ROAD:
    returnValue = screenCalcRoad(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    break;
  case BUILDING:
    returnValue = screenCalcBuilding(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    break;
  case FOREST:
    returnValue = screenCalcForest(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    break;
  case RIVER:
    returnValue = screenCalcRiver(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    break;
  case DEEP_SEA:
    returnValue = screenCalcDeepSea(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    break;
  case BOAT:
    returnValue = screenCalcBoat(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    break;
  case CRATER:
    returnValue = screenCalcCrater(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    break;
  default:
    returnValue = currentPos;
    break;
  }
  return returnValue;
}

/* The tile a square is drawn with, and in *mineOut whether a mine shows on
 * it. Writes nothing else, so it can be asked about any square of the map. */
static BYTE lv_screenCalcSquareMine(BYTE xValue, BYTE yValue, bool *mineOut) {
  baseAlliance ba;  /* The allience of a base */
  BYTE returnValue; /* Value to return */
  /* The pillboxes the view is made from: the lag view's drawing copies while
     lv_screenUpdateView has them, else the present. */
  pillboxes *pb = (s_viewPb != NULL) ? s_viewPb : &g_lv->pb;

  *mineOut = FALSE;
  /* Set up Items */
  if ((lv_pillsExistPos(pb,xValue,yValue)) == TRUE) {
    returnValue = lv_pillsGetScreenHealth(pb, xValue, yValue,
                                          g_lv->rules.pillMaxArmour);
  } else if ((lv_basesExistPos(&g_lv->bs,xValue,yValue)) == TRUE) {
     ba = lv_basesGetAlliancePos(&g_lv->bs, xValue, yValue);
    switch (ba) {
    case baseOwnGood:
      returnValue = BASE_GOOD;
      break;
    case baseAllieGood:
      returnValue = BASE_GOOD;
      break;
    case baseNeutral:
      returnValue = BASE_NEUTRAL;
      break;
    case baseDead:
      if (lv_basesAmOwner(&g_lv->bs, lv_playersGetSelf(), xValue, yValue) == TRUE) {
        returnValue = BASE_GOOD;
      } else {
        returnValue = BASE_EVIL;
      }
      break;
    case baseEvil:
    default:
      /* Base Evil */
      returnValue = BASE_EVIL;
    }
  }  else {
    returnValue = lv_screenCalcGround(xValue, yValue, mineOut);
  }
  return returnValue;
}

/*********************************************************
*NAME:          lv_screenUpdateView
*AUTHOR:        John Morrison
*CREATION DATE: 29/10/98
*LAST MODIFIED: 29/10/98
*PURPOSE:
*  Updates the values in the view area
*
*ARGUMENTS:
* value - The update type (Helps in optimisations)
*********************************************************/
void lv_screenUpdateView(updateType value) {
  /* int (not BYTE): the loops run to ssx/ssy inclusive, which clamp to 255 at
   * a fullscreen, zoomed-out viewport. A BYTE counter would wrap 255->0 at
   * count++ and keep satisfying count <= 255, looping forever (hard lockup). */
  int count;    /* Looping Variables */
  int count2;
  int ssx = lv_screenGetSizeX();
  int ssy = lv_screenGetSizeY();
  /* The lag view's drawing copies (see "Player lag" at the top). */
  struct pillsObj lagPills;
  pillboxes lagPb = &lagPills;
  map lagMp = &s_lagMapDraw;

  if (g_lv->logLoaded == FALSE) {
    return;
  }

  if (g_lv->centredTank == FALSE || value == redraw) {
    /* The arrow-key nudge, in int and then clamped: a bare BYTE decrement at
     * column 0 jumped the view to column 255, and an increment past the edge
     * drew the wrapped borders like every other unclamped writer. */
    int ox = g_lv->xOffset;
    int oy = g_lv->yOffset;
    if (value == left || value == right || value == up || value == down) {
      lv_screenFirstViewCancel();
    }
    if (value == left) {
      ox--;
    } else if (value == right) {
      ox++;
    } else if (value == up) {
      oy--;
    } else if (value == down) {
      oy++;
    }
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    if (ox > 255) ox = 255;
    if (oy > 255) oy = 255;
    g_lv->xOffset = (BYTE)ox;
    g_lv->yOffset = (BYTE)oy;
    lv_screenClampOffsets();
  }

  /* Iterate sizeX+1 by sizeY+1 to populate one extra column and row
   * beyond the visible viewport. The margin tile is shown when sub-tile
   * scrolling shifts the final blit, eliminating the trailing-edge
   * bleed. The margin coords reach 255 at the map boundary, which is
   * still in-range for lv_mapGetPos; adjacency reads inside
   * lv_screenCalcSquare wrap (BYTE +1 of 255 -> 0) but only when
   * subPx == 0, in which case the blit's srcRect clips the margin
   * tile from view, so the wrong adjacency is never user-visible. */
  s_viewPb = lv_lagViewPills(&lagPills) ? &lagPb : NULL;
  s_viewMp = lv_lagViewMap() ? &lagMp : NULL;
  for (count=0;count <= ssx; count++) {
    for (count2=0;count2 <= ssy; count2++) {
      *((*g_lv->view).screenItem+((ssx+1)*count2)+count) = lv_screenCalcSquare((BYTE) (count+g_lv->xOffset),(BYTE) (count2+g_lv->yOffset), count, count2);
    }
  }
  s_viewPb = NULL;
  s_viewMp = NULL;
}



/* The frame (timeRunning + 1, 0 for none) on which a recorded health event
   took each pill from above 0 armour to 0: the hit that killed it. Read by
   the builder hit box through lv_screenPillHitNow. A stamp, not a flag, so a
   seek or a rewind that does not read that frame again never shows it. */
static uint32_t s_pillHitAt[MAX_PILLS];

/* A recorded health event for pill `pill` (0 based): notes a hit that killed
   it, then sets the armour. pillbox.c's accessors number the pills from 1. */
static void lv_screenPillSetHealth(BYTE pill, BYTE health) {
  if (pill < MAX_PILLS && g_lv->pb != NULL) {
    pillbox item;
    item.armour = 0;
    lv_pillsGetPill(&g_lv->pb, &item, (BYTE)(pill + 1));
    if (item.armour > 0 && health == 0) {
      s_pillHitAt[pill] = g_lv->timeRunning + 1;
    }
  }
  lv_pillsSetHealth(&g_lv->pb, pill, health);
}

bool lv_screenPillHitNow(BYTE pill) {
  if (pill >= MAX_PILLS || g_lv == NULL) return false;
  return s_pillHitAt[pill] != 0 && s_pillHitAt[pill] == g_lv->timeRunning + 1;
}

/* The squares a recorded map change shows a shell's hit on, each with the
   frame (timeRunning + 1) of the change. Read by the builder hit box through
   lv_screenSquareHitNow. Stamps, as for the pills; a frame holds few such
   hits, so a small ring is enough. */
#define LV_SQUARE_HIT_SLOTS 64
typedef struct {
  BYTE     x, y;
  uint32_t at;
} LvSquareHit;
static LvSquareHit s_squareHitAt[LV_SQUARE_HIT_SLOTS];
static unsigned    s_squareHitNext = 0;

/* Whether a map change from old to terrain is what a shell's hit on that
   square makes (shellsCalcCollision): a wall to rubble (its last hit), a
   forest to grass, a boat to river, and, for a boat's shell, grass to swamp,
   swamp or rubble to river and a bridge to river. Each is a hit on the
   square (outSquareHit). Mines are left out of both: a shell keeps them.
   The hits that change a square to something solid (a wall to a half
   building) or change nothing are not needed or not recorded. Two other
   changes look the same: a tank boarding a boat (boat to river) and a
   builder cutting a tree (forest to grass). They stamp the square too, which
   matters only for a blast on that square on that same frame. */
static bool lv_screenShellHitChange(BYTE old, BYTE terrain) {
  if (old >= MINE_START && old <= MINE_END) old = (BYTE)(old - MINE_SUBTRACT);
  if (terrain >= MINE_START && terrain <= MINE_END) terrain = (BYTE)(terrain - MINE_SUBTRACT);
  switch (old) {
    case BUILDING:
    case HALFBUILDING:
      return terrain == RUBBLE;
    case FOREST:
      return terrain == GRASS;
    case GRASS:
      return terrain == SWAMP;
    case BOAT:
    case SWAMP:
    case RUBBLE:
    case ROAD:
      return terrain == RIVER;
    default:
      return false;
  }
}

/* A recorded map change: notes a shell's hit on the square, then sets the
   square. */
static void lv_screenMapChange(BYTE x, BYTE y, BYTE terrain) {
  BYTE old = lv_mapGetPos(&g_lv->mp, x, y);
  if (lv_screenShellHitChange(old, terrain)) {
    LvSquareHit *w = &s_squareHitAt[s_squareHitNext];
    w->x = x;
    w->y = y;
    w->at = g_lv->timeRunning + 1;
    s_squareHitNext = (s_squareHitNext + 1) % LV_SQUARE_HIT_SLOTS;
  }
  lv_mapSetPos(&g_lv->mp, x, y, terrain);
}

bool lv_screenSquareHitNow(BYTE x, BYTE y) {
  unsigned i;
  if (g_lv == NULL) return false;
  for (i = 0; i < LV_SQUARE_HIT_SLOTS; i++) {
    const LvSquareHit *w = &s_squareHitAt[i];
    if (w->at != 0 && w->at == g_lv->timeRunning + 1 && w->x == x && w->y == y) {
      return true;
    }
  }
  return false;
}

/*********************************************************
*NAME:          lv_screenSetup
*AUTHOR:        John Morrison
*CREATION DATE: 28/10/98
*LAST MODIFIED: 28/10/98
*PURPOSE:
*  Sets up all the variables - Should be run when the
*  program starts.
*
*ARGUMENTS:
*
*********************************************************/
void lv_screenSetup() {
  int a = 0;
  memset(s_pillHitAt, 0, sizeof(s_pillHitAt));
  memset(s_squareHitAt, 0, sizeof(s_squareHitAt));
  s_squareHitNext = 0;
  /* Every load path runs through here, so drop the previous log's recorded
     settings before the new one's walk can collect its own. */
  lv_screenStoreGameSettings(NULL, 0);
  s_gameSettingsWalked = FALSE;
  lv_pingReset();
  lv_builderTripsReset();
  s_mapNameRecord = FALSE;
  g_lv->gmeStartDelay = 0;
  g_lv->gmeLength = UNLIMITED_GAME_TIME;
  g_lv->isPlaying = FALSE;
  g_lv->logLoaded = FALSE;
  g_lv->xOffset = 127;
  g_lv->yOffset = 127;
  g_lv->subPxX  = 0;
  g_lv->subPxY  = 0;
  /* Where the view opens until the host places it (lv_first_view.h). The
   * viewer and the live spectator place it; the embedded reel never does,
   * and keeps this. */
  s_firstViewPending = TRUE;
  s_firstViewAsked = 0;
  /* Every load runs through here after the host has sized the tile grid, and
   * the embedded reel's grid can be wider than half the map at 0.5x. Left at
   * 127 the view would open past column 255 and wrap, so the default is
   * pulled down to the widest the grid allows. */
  lv_screenClampOffsets();
  s_sceneLandEdits++;
  lv_mapCreate(&g_lv->mp);
  lv_pillsCreate(&g_lv->pb);
  lv_startsCreate(&g_lv->ss);
  lv_basesCreate(&g_lv->bs);
  lv_playersCreate();
  lv_playersSetSelf(0);
  /* A log opens with the first player selected. Only here: once the user
     has selected a tank, or none, nothing puts this back. */
  lv_playersSetSelected(0);
  lvTankStockSeen = FALSE;
  g_lv->shs = lv_shellsCreate();
  lv_screenShellsForget();
  if (g_lv->view != NULL) {
    free((*g_lv->view).screenItem);
    Dispose(g_lv->view);
  }
  New(g_lv->view);
  if (g_lv->view != NULL) {
    (*g_lv->view).screenItem = malloc((lv_screenGetSizeX()+2) * (lv_screenGetSizeY()+2));
  }
  if (g_lv->mineView != NULL) {
    free((*g_lv->mineView).mineItem);
    free(g_lv->mineView);
  }
  a = (lv_screenGetSizeX()+1) * (lv_screenGetSizeY()+1);
  New(g_lv->mineView);
  if (g_lv->mineView != NULL) {
    (*g_lv->mineView).mineItem = malloc(a * sizeof(bool));
  }

  lv_screenUpdateView(redraw);
}

/*********************************************************
*NAME:          lv_screenDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 28/10/98
*LAST MODIFIED: 28/10/98
*PURPOSE:
*  Destroys the structures Should be called on
*  program exit
*
*ARGUMENTS:
*
*********************************************************/
void lv_screenDestroy() {
  if (g_lv->mp != NULL) {
    lv_mapDestroy(&g_lv->mp);
    g_lv->mp = NULL;
  }
  if (g_lv->pb != NULL) {
    lv_pillsDestroy(&g_lv->pb);
    g_lv->pb = NULL;
  }
  if (g_lv->ss != NULL) {
    lv_startsDestroy(&g_lv->ss);
    g_lv->ss = NULL;
  }
  if (g_lv->bs != NULL) {
    lv_basesDestroy(&g_lv->bs);
    g_lv->bs = NULL;
  }
  lv_playersDestroy();
  if (g_lv->shs != NULL) {
    lv_shellsDestroy(&g_lv->shs);
    g_lv->shs = NULL;
  }
  lv_screenShellsForget();
  if (g_lv->view != NULL) {
    free((*g_lv->view).screenItem);
    Dispose(g_lv->view);
    g_lv->view = NULL;
  }
  if (g_lv->mineView != NULL) {
    free((*g_lv->mineView).mineItem);
    Dispose(g_lv->mineView);
    g_lv->mineView = NULL;
  }
  g_lv->isPlaying = FALSE;
  g_lv->logLoaded = FALSE;
}

void lv_frontEndDrawMainScreen(screen *value, screenMines *mineView, screenTanks *tks, screenGunsight *gs, screenBullets *sBullet, screenLgm *lgms, int32_t srtDelay, bool isPillView, int edgeX, int edgeY);


/* The shells the lag view draws for lagFrame, put into *out in the order
   they are drawn: the frame's shells at the old time, the chosen player's
   own shells from the present frame, and the early blasts in place of the
   server explosions they hide (Screen-True Local Explosions,
   lv_early_blast.h). keep[i] is set to whether the frame's shell i was put
   in. lv_screenUpdate's 2D view and the 3D view's feed both draw these. */
static void lv_screenLagShells(const LvLagFrame *lagFrame, shells *out, bool *keep) {
  int i;
  const LvLagFrame *now = &s_lagRing.frames[s_lagRing.newest];
  /* A frame's shells are in the reverse of the game's draw order (the
     viewer's shell list is built front first), and lagShells draws in
     the order items go in. So the kept shells go in from the end of the
     frame, and the newest explosion is drawn on top, as in the game. */
  /* Screen-True Local Explosions (lv_early_blast.h): each early
     blast of the chosen player hides its server explosion, one record
     per frame. */
  LvBlastPt explPts[LV_LAG_SHELLS_MAX];
  int explIdx[LV_LAG_SHELLS_MAX];
  bool hidden[LV_LAG_SHELLS_MAX];
  int nExpl = 0;
  for (i = 0; i < lagFrame->shellCount; i++) {
    const LvLagShell *sh = &lagFrame->shells[i];
    /* The chosen player's own shells come from the present frame. A
       shell has one owner in every frame (lv_lagApplyShellIdEvents), so
       each one is drawn from one of the two. */
    keep[i] = ((int) sh->owner != s_lagViewSlot);
    if (keep[i] && lv_earlyBlastIsExplFrame(sh->frame)) {
      explPts[nExpl].wx = lv_lagWorld(sh->mx, sh->px);
      explPts[nExpl].wy = lv_lagWorld(sh->my, sh->py);
      explPts[nExpl].frame = sh->frame;
      explIdx[nExpl++] = i;
    }
  }
  if (nExpl > 0) {
    int k;
    lv_earlyBlastHideRecords(&s_earlyBlastList, s_lagViewSlot, lagFrame->ms, explPts, nExpl,
                             hidden);
    for (k = 0; k < nExpl; k++) {
      if (hidden[k]) {
        keep[explIdx[k]] = FALSE;
      }
    }
  }
  for (i = lagFrame->shellCount - 1; i >= 0; i--) {
    const LvLagShell *sh = &lagFrame->shells[i];
    if (keep[i]) {
      lv_shellsAddItem(out, sh->mx, sh->my, sh->px, sh->py, sh->frame);
    }
  }
  for (i = now->shellCount - 1; i >= 0; i--) {
    const LvLagShell *sh = &now->shells[i];
    if ((int) sh->owner == s_lagViewSlot) {
      lv_shellsAddItem(out, sh->mx, sh->my, sh->px, sh->py, sh->frame);
    }
  }
  /* The early blasts, at the present where the own shells ended. */
  for (i = 0; i < LV_EARLY_BLAST_MAX; i++) {
    const LvEarlyBlast *b = &s_earlyBlastList.b[i];
    BYTE frame;
    if ((int) b->owner != s_lagViewSlot) {
      continue;
    }
    frame = lv_earlyBlastFrameAt(b, now->ms);
    if (frame != 0) {
      lv_shellsAddItem(out, lv_lagMapOf(b->wx), lv_lagMapOf(b->wy),
                       lv_lagPixelOf(b->wx), lv_lagPixelOf(b->wy), frame);
    }
  }
}

/*********************************************************
*NAME:          lv_screenUpdate
*AUTHOR:        John Morrison
*CREATION DATE: 28/10/98
*LAST MODIFIED: 28/10/98
*PURPOSE:
*  Updates the screen. Takes numerous directions
*
*ARGUMENTS:
*  value - Pointer to the starts structure
*********************************************************/
void lv_screenUpdate(updateType value) {
  screenTanks st;
  screenBullets sb;
  screenLgm sl;
  const LvLagFrame *lagFrame; /* the lag view's frame; NULL draws the present */
  const LvLagFrame *lagLgmTestFrame; /* the frame of the builders the server tests */
  const LvLagFrame *lagLgmShowFrame; /* the frame the builders are drawn from */
  shells lagShells = NULL;


  screenLgmCreate(&sl);
  sb = screenBulletsCreate();
  screenTanksCreate(&st);

  if (g_lv->logLoaded == FALSE) {
    return;
  }

  lv_screenUpdateView(value);
  s_newBlastN = 0;
  lagFrame = lv_lagViewFrame(NULL, &lagLgmTestFrame);
  /* The builders are drawn from the pillboxes' frame, one round trip back,
     as a client puts them on its screen when the snapshot gets there. Their
     hit boxes stay at the server's builder rewind (lagLgmTestFrame), as the
     server tested them. A NULL frame is the present. */
  lagLgmShowFrame = lv_lagViewMapFrame();
  if (lagFrame != NULL) {
    /* The lag view: the other tanks, the builders and the shells where the
       chosen player's screen showed them. The player's own client drew
       its own shells at once, from its own tank, so those come from the
       present frame (lv_lagViewFrame has checked
       the newest frame is the playhead's). A shell with no clear
       owner stays at the old time. The pillboxes, the map squares and the
       builders are one round trip back, from the frame lv_screenUpdateView
       above took them from (lv_lagViewMapFrame). */
    const LvLagFrame *now = &s_lagRing.frames[s_lagRing.newest];
    int i;
    lv_playersSetLagFrame(lagFrame, s_lagViewSlot);
    lagShells = lv_shellsCreate();
    bool keep[LV_LAG_SHELLS_MAX];
    lv_screenLagShells(lagFrame, &lagShells, keep);
    {
      /* The new explosions, for the dot and the frame 8 picture: the old
         time's shells and the own shells as the history noted them when
         it took each frame (isNew, from the map's own step before), and
         the early blasts against themselves one step before. */
      LvHitBlastRec cur[LV_NEW_BLAST_MAX];
      LvHitBlastRec prev[LV_HITBOX_BLAST_PREV_MAX];
      int nCur = 0, nPrev = 0;
      bool prevFull = false;

      for (i = 0; i < lagFrame->shellCount; i++) {
        const LvLagShell *sh = &lagFrame->shells[i];
        if (keep[i] && sh->isNew && lvHitboxIsBlastFrame(sh->frame) &&
            s_newBlastN < LV_NEW_BLAST_MAX) {
          s_newBlast[s_newBlastN].mx = sh->mx;
          s_newBlast[s_newBlastN].my = sh->my;
          s_newBlast[s_newBlastN].px = sh->px;
          s_newBlast[s_newBlastN].py = sh->py;
          s_newBlast[s_newBlastN].frame = sh->frame;
          s_newBlastN++;
        }
      }
      for (i = now->shellCount - 1; i >= 0; i--) {
        const LvLagShell *sh = &now->shells[i];
        if ((int) sh->owner == s_lagViewSlot && sh->isNew && lvHitboxIsBlastFrame(sh->frame) &&
            s_newBlastN < LV_NEW_BLAST_MAX) {
          s_newBlast[s_newBlastN].mx = sh->mx;
          s_newBlast[s_newBlastN].my = sh->my;
          s_newBlast[s_newBlastN].px = sh->px;
          s_newBlast[s_newBlastN].py = sh->py;
          s_newBlast[s_newBlastN].frame = sh->frame;
          s_newBlastN++;
        }
      }

      for (i = 0; i < LV_EARLY_BLAST_MAX; i++) {
        const LvEarlyBlast *b = &s_earlyBlastList.b[i];
        BYTE frame, before;
        if ((int) b->owner != s_lagViewSlot) {
          continue;
        }
        frame = lv_earlyBlastFrameAt(b, now->ms);
        before = (now->ms >= LV_LAG_ENTRY_MS)
                     ? lv_earlyBlastFrameAt(b, now->ms - LV_LAG_ENTRY_MS) : 0;
        if (frame != 0 && nCur < LV_NEW_BLAST_MAX) {
          cur[nCur].mx = lv_lagMapOf(b->wx);
          cur[nCur].my = lv_lagMapOf(b->wy);
          cur[nCur].px = lv_lagPixelOf(b->wx);
          cur[nCur].py = lv_lagPixelOf(b->wy);
          cur[nCur].frame = frame;
          nCur++;
        }
        if (before != 0 && nPrev >= LV_HITBOX_BLAST_PREV_MAX) {
          prevFull = true;
        } else if (before != 0) {
          prev[nPrev].mx = lv_lagMapOf(b->wx);
          prev[nPrev].my = lv_lagMapOf(b->wy);
          prev[nPrev].px = lv_lagPixelOf(b->wx);
          prev[nPrev].py = lv_lagPixelOf(b->wy);
          prev[nPrev].frame = before;
          nPrev++;
        }
      }
      if (nCur > 0) {
        lv_screenNoteNewBlasts(prev, nPrev, now->ms >= LV_LAG_ENTRY_MS && !prevFull, cur, nCur);
      }
    }
  } else {
    s_newBlastN = lv_screenShellsNewBlasts(s_newBlast, LV_NEW_BLAST_MAX);
  }
  {
    int rightEdge = (int)g_lv->xOffset + lv_screenGetSizeX();
    int bottomEdge = (int)g_lv->yOffset + lv_screenGetSizeY();
    if (rightEdge > 255) rightEdge = 255;
    if (bottomEdge > 255) bottomEdge = 255;
    /* Set even with no tanks' frame: the pillboxes' frame can be held when
       the tanks' is not, and the builders go with the pillboxes. */
    lv_playersSetLagLgmFrames(lagLgmShowFrame, lagLgmTestFrame);
    lv_playersMakeScreenLgm(&sl, g_lv->xOffset, (BYTE) rightEdge, g_lv->yOffset, (BYTE) bottomEdge);
    lv_shellsCalcScreenBullets(lagFrame != NULL ? &lagShells : &g_lv->shs, &sb, g_lv->xOffset, (BYTE) rightEdge, g_lv->yOffset, (BYTE) bottomEdge);
    lv_playersMakeScreenTanks(&st, g_lv->xOffset, (BYTE) rightEdge, g_lv->yOffset, (BYTE) bottomEdge);
  }
  lv_frontEndDrawMainScreen(&g_lv->view, &g_lv->mineView, &st, NULL, &sb, &sl, 0, FALSE, 0, 0);
  /* The game view's tank names and the builders' hit boxes read the frames
     while it draws, so they are put back only after. */
  lv_playersSetLagFrame(NULL, -1);
  if (lagFrame != NULL) {
    lv_shellsDestroy(&lagShells);
  }
  screenTanksDestroy(&st);
  screenBulletsDestroy(&sb);
  screenLgmDestroy(&sl);
}

static void lvSceneItems(LvSceneFeed *out);
static void lvSceneDeadBases(LvSceneFeed *out);

/* What the squares lv_screenSceneFeed last worked out were worked out from.
 * Playback changes the map, the pillboxes, the bases and the alliances their
 * colours follow only in a tick, which moves timeRunning; a seek moves the
 * seek serial; a load and the square setters (lv_screenSetPos and the rest)
 * move s_sceneLandEdits. While none of it has moved, the squares the last
 * feed gave are still right and are not worked out again. */
typedef struct {
  bool               valid;
  const void        *lv;      /* the decoder, g_lv */
  const LvSceneFeed *out;
  uint32_t           timeMs;
  uint32_t           seek;
  uint32_t           edits;
  BYTE               self;
  int                pillMax;
  int                lagSlot;
  const LvLagFrame  *lagFrame;
  bool               lagMap, lagPills;
  int                x0, y0, x1, y1;
} LvSceneLandKey;
static LvSceneLandKey s_sceneLandKey;
static unsigned       s_sceneLandBuilds = 0;

unsigned lv_screenSceneLandBuilds(void) { return s_sceneLandBuilds; }

/* The 3D view's feed (lv_scene_feed.h): the lists lv_screenUpdate builds for
 * the part of the map the 2D view shows, built for the whole map, and every
 * square's tile. */
bool lv_screenSceneFeed(LvSceneFeed *out, bool whole) {
  screenTanks st;
  screenBullets sb;
  screenLgm sl;
  const LvLagFrame *lagFrame;
  const LvLagFrame *lagLgmTestFrame;
  shells lagShells = NULL;
  /* The lag view's drawing copies, as lv_screenUpdateView takes them. */
  struct pillsObj lagPills;
  pillboxes lagPb = &lagPills;
  map lagMp = &s_lagMapDraw;
  int x0 = 0, y0 = 0, x1 = LV_SCENE_MAP - 1, y1 = LV_SCENE_MAP - 1;
  int x, y, i, n;

  if (g_lv == NULL || out == NULL || g_lv->logLoaded == FALSE) {
    return FALSE;
  }

  out->haveLand = lv_screenLandBox(&out->landX0, &out->landY0, &out->landX1,
                                   &out->landY1) != 0;
  if (!whole) {
    if (out->haveLand) {
      /* A square's tile depends on its eight neighbours, and a shell can
         make a crater a little way off the land. */
      x0 = out->landX0 - 3; y0 = out->landY0 - 3;
      x1 = out->landX1 + 3; y1 = out->landY1 + 3;
      if (x0 < 0) x0 = 0;
      if (y0 < 0) y0 = 0;
      if (x1 > LV_SCENE_MAP - 1) x1 = LV_SCENE_MAP - 1;
      if (y1 > LV_SCENE_MAP - 1) y1 = LV_SCENE_MAP - 1;
    } else {
      x1 = y1 = -1;
    }
  }
  /* In the lag view the squares and the pillboxes are those the 2D view
     draws: one round trip back (lv_lagViewMapFrame). */
  s_viewPb = lv_lagViewPills(&lagPills) ? &lagPb : NULL;
  s_viewMp = lv_lagViewMap() ? &lagMp : NULL;
  {
    LvSceneLandKey key;
    memset(&key, 0, sizeof key);
    key.valid = TRUE;
    key.lv = g_lv;
    key.out = out;
    key.timeMs = g_lv->timeRunning;
    key.seek = lv_screenSeekSerial();
    key.edits = s_sceneLandEdits;
    key.self = lv_playersGetSelf();
    key.pillMax = g_lv->rules.pillMaxArmour;
    key.lagSlot = s_lagViewSlot;
    key.lagFrame = lv_lagViewMapFrame();
    key.lagMap = (s_viewMp != NULL);
    key.lagPills = (s_viewPb != NULL);
    key.x0 = x0; key.y0 = y0; key.x1 = x1; key.y1 = y1;
    if (!whole && s_sceneLandKey.valid &&
        ((s_sceneLandKey.x0 <= x0 && s_sceneLandKey.y0 <= y0 &&
          s_sceneLandKey.x1 >= x1 && s_sceneLandKey.y1 >= y1) || x1 < x0)) {
      /* The last feed worked out these squares, and maybe more. */
      key.x0 = s_sceneLandKey.x0; key.y0 = s_sceneLandKey.y0;
      key.x1 = s_sceneLandKey.x1; key.y1 = s_sceneLandKey.y1;
    }
    if (!whole && memcmp(&key, &s_sceneLandKey, sizeof key) == 0) {
      /* Nothing the squares are made from has moved: out still holds them. */
      x1 = x0 - 1;
    } else {
      key.x0 = x0; key.y0 = y0; key.x1 = x1; key.y1 = y1;
      memcpy(&s_sceneLandKey, &key, sizeof key); /* padding too, for memcmp */
      s_sceneLandBuilds++;
    }
  }
  for (x = x0; x <= x1; x++) {
    for (y = y0; y <= y1; y++) {
      bool mine = FALSE;
      out->tile[x][y] = lv_screenCalcSquareMine((BYTE) x, (BYTE) y, &mine);
      out->mine[x][y] = mine ? 1 : 0;
      /* The ground under a pillbox, which the 3D view stands it on. */
      out->under[x][y] = LV_SCENE_NO_UNDER;
      if (lv_pillsExistPos(s_viewPb != NULL ? s_viewPb : &g_lv->pb, (BYTE) x,
                           (BYTE) y) == TRUE) {
        bool underMine = FALSE;
        out->under[x][y] = lv_screenCalcGround((BYTE) x, (BYTE) y, &underMine);
      }
    }
  }

  out->teamColours = g_lv->useTeamColours && lv_playersHasPerspective() == FALSE;
  lvSceneItems(out);
  lvSceneDeadBases(out);
  s_viewPb = NULL;
  s_viewMp = NULL;

  screenLgmCreate(&sl);
  sb = screenBulletsCreate();
  screenTanksCreate(&st);
  lagFrame = lv_lagViewFrame(NULL, &lagLgmTestFrame);
  if (lagFrame != NULL) {
    /* The tanks, builders and shells as lv_screenUpdate draws them. */
    bool keep[LV_LAG_SHELLS_MAX];
    lv_playersSetLagFrame(lagFrame, s_lagViewSlot);
    lagShells = lv_shellsCreate();
    lv_screenLagShells(lagFrame, &lagShells, keep);
  }
  /* The builders from the pillboxes' frame, one round trip back, as
     lv_screenUpdate draws them, even with no tanks' frame. */
  lv_playersSetLagLgmFrames(lv_lagViewMapFrame(), lagLgmTestFrame);
  lv_playersMakeScreenLgm(&sl, 0, 255, 0, 255);
  lv_shellsCalcScreenBullets(lagFrame != NULL ? &lagShells : &g_lv->shs, &sb, 0, 255, 0, 255);
  lv_playersMakeScreenTanks(&st, 0, 255, 0, 255);
  lv_playersSetLagFrame(NULL, -1);
  if (lagFrame != NULL) {
    lv_shellsDestroy(&lagShells);
  }

  out->tankCount = 0;
  n = screenTanksGetNumEntries(&st);
  for (i = 1; i <= n && out->tankCount < LV_SCENE_MAX_TANKS; i++) {
    LvSceneTank *t = &out->tanks[out->tankCount++];
    char name[FILENAME_MAX];
    BYTE team = 0, dir = 0;
    bool onBoat = FALSE;
    name[0] = '\0';
    screenTanksGetItem(&st, (BYTE) i, &t->mx, &t->my, &t->px, &t->py, &t->frame, &t->slot, name);
    screenTanksGetLook(&st, (BYTE) i, &team, &dir, &onBoat);
    if (t->mx == 0 || t->my == 0 || t->mx == LV_SCENE_MAP - 1 ||
        t->my == LV_SCENE_MAP - 1) {
      /* A tank that is dead and waiting to come back is recorded on the
         map's edge, at 255,255. The 2D map never has that square in its
         window; here the whole map is listed, and the view would follow
         the tank into the corner. It is left out, and the view stays
         where the tank died. */
      out->tankCount--;
      continue;
    }
    screenTanksGetSubPixel(&st, (BYTE) i, &t->wx, &t->wy, &t->angle);
    /* The recording holds 16 directions; the view is given one that turns
       steadily between them. */
    t->angle = lv_turnDrawnAngle(t->slot, (BYTE)(t->angle >> 4));
    t->colour = lv_screenTeamColour(team);
    /* The bare name: the screen name carries the player's address too. */
    name[0] = '\0';
    lv_playersGetPlayerName(t->slot, name, sizeof(name));
    snprintf(t->name, sizeof(t->name), "%s", name);
    /* Its armour as the recording states it, for the smoke from a damaged
       tank. A recording is watched after the fact, so every tank's may be
       shown, as the Tank panel shows it. */
    t->damage = -1.0f;
    if (t->slot < MAX_TANKS && g_lv->tankInv[t->slot].stated &&
        g_lv->rules.tankFullArmour > 0) {
      float d = 1.0f - (float)g_lv->tankInv[t->slot].armour /
                           (float)g_lv->rules.tankFullArmour;
      t->damage = d < 0.0f ? 0.0f : d;
    }
  }
  out->lgmCount = 0;
  n = screenLgmGetNumEntries(&sl);
  for (i = 1; i <= n && out->lgmCount < LV_SCENE_MAX_TANKS; i++) {
    LvSceneThing *t = &out->lgms[out->lgmCount++];
    screenLgmGetItem(&sl, (BYTE) i, &t->mx, &t->my, &t->px, &t->py, &t->frame);
    screenLgmGetSubPixel(&sl, (BYTE) i, &t->wx, &t->wy);
  }
  out->bulletCount = 0;
  n = screenBulletsGetNumEntries(&sb);
  for (i = 1; i <= n && out->bulletCount < LV_SCENE_MAX_THINGS; i++) {
    LvSceneThing *t = &out->bullets[out->bulletCount++];
    screenBulletsGetItem(&sb, i, &t->mx, &t->my, &t->px, &t->py, &t->frame);
    screenBulletsGetSubPixel(&sb, i, &t->wx, &t->wy);
  }

  screenTanksDestroy(&st);
  screenBulletsDestroy(&sb);
  screenLgmDestroy(&sl);
  return TRUE;
}

/* The tank the 3D view's camera follows: the one selected, else the one
 * whose view the map shows. -1 when that player has no tank to follow. */
int lv_screenScene3dFollowSlot(void) {
  int slot = lv_screenSelectedTank();
  if (slot < 0) {
    slot = lv_screenFollowedSlot();
  }
  return (slot >= 0 && slot < MAX_TANKS) ? slot : -1;
}

/*********************************************************
*NAME:          lv_screenSetPos
*AUTHOR:        John Morrison
*CREATION DATE: 28/10/98
*LAST MODIFIED: 28/10/98
*PURPOSE:
*  Sets the value of a square in the structure
*
*ARGUMENTS:
*  xValue - The X co-ordinate
*  yValue - The Y co-ordinate
*  terrain - Terraint to set to
*********************************************************/
void lv_screenSetPos(BYTE xValue, BYTE yValue, BYTE terrain) {
  s_sceneLandEdits++;
  lv_mapSetPos(&g_lv->mp, xValue, yValue, terrain);
  lv_basesDeleteBase(&g_lv->bs, xValue, yValue);
  lv_startsDeleteStart(&g_lv->ss, xValue, yValue);
  lv_pillsDeletePill(&g_lv->pb, xValue, yValue);
}

/*********************************************************
*NAME:          lv_screenGetPos
*AUTHOR:        John Morrison
*CREATION DATE: 28/10/98
*LAST MODIFIED: 28/10/98
*PURPOSE:
*  Gets the value of a square in the structure
*  Return DEEP_SEA if out of range
*
*ARGUMENTS:
*  value  - Pointer to the screen structure
*  xValue - The X co-ordinate
*  yValue - The Y co-ordinate
*********************************************************/
BYTE lv_screenGetPos(screen *value,BYTE xValue, BYTE yValue) {
  BYTE returnValue = DEEP_SEA; /* Value to return */

  /* Buffer holds sizeX+1 by sizeY+1 tiles (visible + 1-tile margin for
   * sub-tile scrolling). Stride is sizeX+1. */
  if (xValue <= lv_screenGetSizeX() && yValue <= lv_screenGetSizeY()) {
      returnValue = *((*g_lv->view).screenItem+(yValue*(lv_screenGetSizeX()+1)+xValue));
  }
  return returnValue;
}

#include "lv_log.h"
void lv_windowAddEvent(int eventType, int kind, int mapX, int mapY, char *msg);

/* --- Scenario presentation --------------------------------------------
 * The panels, scores, announcement, markers and status lines a scenario put
 * up, as the recording's log_ScnPanel, log_ScnScore, log_ScnAnnounce,
 * log_ScnMarker and log_ScnStatus records state them, kept in g_lv->pres.
 * Each record replaces the state for its own key — one panel row, one score,
 * the announcement, one marker or one status row — so what a store holds at
 * a time is what the last record for its key up to that time left there.
 *
 * Each slot's lobby team rides the same index, from log_TeamSet, because a
 * team panel is drawn for the players on that team and the snapshots do not
 * carry the team either. Only the store is shared: the newswire line a
 * log_TeamSet posts stays in playback's own case, so a rebuild posts none.
 * The walk indexes framed files only, so a v1 log's log_TeamSet records are
 * never indexed and its teams are lost at the first seek; a v1 log carries no
 * panels for a team to pick between. A team given before the recording
 * starts (a log with no lobby, or a spectator's seed) is not known until the
 * next log_TeamSet for that slot.
 *
 * Playback applies each record as it passes it. The snapshots carry none of
 * this, so a jump of the playhead cannot be followed by playback alone. The
 * load walk checks every one of these records once and indexes the ones that
 * pass, with the key each fills; lv_presRebuild then clears the stores and,
 * for each key, applies the last indexed record at or before the new time. A
 * live feed has no walk and no index, and keeps what playback applied.
 *
 * Every field comes from a file anyone could have written. A record that
 * fails a check is consumed and changes nothing. */

/* The keys, one per store a record can fill: the panel rows, the slot
   scores, the team scores for teams 1 to 15, the announcement, the markers
   and each slot's team. */
#define LV_PRES_KEY_PANEL         0
#define LV_PRES_KEY_PLAYER_SCORE  (LV_PRES_KEY_PANEL + LV_PRES_PANEL_ROWS)
#define LV_PRES_KEY_TEAM_SCORE    (LV_PRES_KEY_PLAYER_SCORE + MAX_TANKS)
#define LV_PRES_KEY_ANNOUNCE      (LV_PRES_KEY_TEAM_SCORE + LV_PRES_TEAMS - 1)
#define LV_PRES_KEY_MARKER        (LV_PRES_KEY_ANNOUNCE + 1)
#define LV_PRES_KEY_SLOT_TEAM     (LV_PRES_KEY_MARKER + SCN_MARKERS_MAX)
#define LV_PRES_KEY_STATUS        (LV_PRES_KEY_SLOT_TEAM + MAX_TANKS)
#define LV_PRES_KEYS              (LV_PRES_KEY_STATUS + LV_PRES_PANEL_ROWS)

/* A key rides in a byte. */
BOLO_STATIC_ASSERT(LV_PRES_KEYS <= 256, lv_pres_key_fits_a_byte);

/* One record that passed its checks, as the load walk found it: the time
   playback reaches it, its type code, the key it fills, where its payload
   starts and its framed length, which is what says whether an announcement
   carries its position bytes. */
typedef struct {
  uint32_t       ms;
  BYTE           code;
  BYTE           key;
  unsigned short frameLen;
  size_t         payloadPos;
} LvPresRecord;

/* Most records the index holds for one recording. It grows as the walk
   finds records, and one past this many sets s_presIndexTruncated. */
#define LV_PRES_INDEX_MAX 65536

/* Sorted by key at the end of the walk, each key's records in file order:
   s_presKeyStart[k] is where key k's run begins, and s_presKeyStart[k + 1]
   where it ends. */
static LvPresRecord *s_presIndex          = NULL;
static int           s_presIndexCount     = 0;
static int           s_presIndexCap       = 0;
static int           s_presKeyStart[LV_PRES_KEYS + 1];
static bool          s_presIndexTruncated = FALSE;
/* Set once the load walk has read the whole file. */
static bool          s_presWalked         = FALSE;
/* A feed has no load walk, so playback indexes each record the first time it
   reads one. s_presLive is set once it has indexed any, s_presLiveLastPos is
   the payload position of the last record it looked at, so a record replayed
   after a seek back is not indexed twice, and s_presIndexUnsorted says records
   were added since the index was last sorted by key. With neither a walk nor
   a record indexed there is nothing to rebuild from, and lv_presRebuild
   leaves the stores alone. */
static bool          s_presLive           = FALSE;
static bool          s_presLiveAny        = FALSE;
static size_t        s_presLiveLastPos    = 0;
static bool          s_presIndexUnsorted  = FALSE;
/* Where a list is parsed to be checked. Static because a parsed list is
   several kilobytes. */
static ScnPanelList  s_presPanelScratch;

/* One record's payload as it came off the stream. */
typedef struct {
  BYTE     code;
  bool     whole;                 /* every byte the lengths named was there */
  BYTE     hdr[6];                /* the fixed bytes ahead of the length */
  unsigned len;                   /* the list's, label's, line's or blob's */
  BYTE     data[SCN_PANEL_MAX];   /* its bytes, when len fits */
  bool     hasPos;                /* an announcement's two position bytes */
  BYTE     pos[2];                /* across, then down */
} LvPresPayload;

/* The payload being read. Static for the same reason as the scratch list,
   and one is enough: nothing reads two at once. */
static LvPresPayload s_presPayload;

static void lv_presClearStores(void) {
  memset(&g_lv->pres, 0, sizeof(g_lv->pres));
}

/* Drop the stores and the index, as every load and close does. */
static void lv_presReset(void) {
  if (g_lv != NULL) {
    lv_presClearStores();
  }
  free(s_presIndex);
  s_presIndex          = NULL;
  s_presIndexCount     = 0;
  s_presIndexCap       = 0;
  s_presIndexTruncated = FALSE;
  s_presWalked         = FALSE;
  s_presLive           = FALSE;
  s_presLiveAny        = FALSE;
  s_presLiveLastPos    = 0;
  s_presIndexUnsorted  = FALSE;
  memset(s_presKeyStart, 0, sizeof(s_presKeyStart));
}

static void lv_presIndexAdd(uint32_t ms, BYTE code, int key,
                            size_t payloadPos, unsigned short frameLen);

/* On a feed, index a record playback has just stored under key, the way the
 * load walk would have indexed it, so a seek back can rebuild the stores from
 * the index. Only a record past every one looked at so far is added: a seek
 * back replays records the feed has already indexed. Payload positions only
 * grow through a feed, and each key's records must stay in that order for the
 * rebuild's search, so the index is marked for a sort rather than kept sorted
 * here. Does nothing on a loaded file, whose walk indexed every record. */
static void lv_presLiveIndex(uint32_t ms, BYTE code, int key,
                             size_t payloadPos, unsigned short frameLen) {
  if (s_presWalked || key < 0) {
    return;
  }
  if (s_presLiveAny && payloadPos <= s_presLiveLastPos) {
    return;
  }
  s_presLiveAny     = TRUE;
  s_presLiveLastPos = payloadPos;
  lv_presIndexAdd(ms, code, key, payloadPos, frameLen);
  s_presLive          = TRUE;
  s_presIndexUnsorted = TRUE;
}

/* A destination pair as the server writes one: team 0 to 15, and 0xFF or a
   player slot. */
static bool lv_presDestValid(BYTE destTeam, BYTE destPlayer) {
  return destTeam < LV_PRES_TEAMS &&
         (destPlayer == 0xFF || destPlayer < MAX_TANKS);
}

/* The panel row a destination pair names, the way the server picks one: a
   player slot wins, else the team, with team 0 the everyone row. -1 for a
   pair out of range. */
static int lv_presPanelRow(BYTE destTeam, BYTE destPlayer) {
  if (!lv_presDestValid(destTeam, destPlayer)) {
    return -1;
  }
  if (destPlayer != 0xFF) {
    return LV_PRES_TEAMS + destPlayer;
  }
  return destTeam;
}

/* Read one of the four records' payloads, or a log_TeamSet's, from the
 * reader's position into *p.
 * Entered just past the event's code byte and its framed length; consumes
 * what the record's own lengths say, whatever they say, so the stream stays
 * aligned whatever the record held. The layouts are
 * docs/replay-format.md's. frameLen is the record's framed length, 0 for an
 * unframed one; only an announcement reads it, for its position bytes. */
static void lv_presReadPayload(BYTE code, unsigned frameLen,
                               LvPresPayload *p) {
  BYTE len = 0;

  memset(p->hdr, 0, sizeof(p->hdr));
  p->code   = code;
  p->len    = 0;
  p->whole  = FALSE;
  p->hasPos = FALSE;
  switch (code) {
  case log_ScnPanel: {
    /* panel id, destTeam, destPlayer, then the list's length as a
       big-endian u16 and that many bytes. */
    unsigned left;

    p->whole = logReadBytes(p->hdr, 5) == 5;
    p->len   = ((unsigned)p->hdr[3] << 8) | (unsigned)p->hdr[4];
    /* A bufferful at a time: what the length says is what has to come off
       the stream, whatever it says. Past SCN_PANEL_MAX the buffer holds only
       the last piece, and the check turns the length down. */
    left = p->len;
    while (left > 0) {
      unsigned want = (left > sizeof(p->data)) ? (unsigned)sizeof(p->data)
                                               : left;
      if (logReadBytes(p->data, (int)want) != (int)want) {
        p->whole = FALSE;
        break;
      }
      left -= want;
    }
    return;
  }
  case log_ScnScore:
    /* kind, target, the score as a big-endian int32, then the label as a
       pascal string. */
  case log_ScnStatus:
    /* destTeam, destPlayer, the countdown's end tick as a big-endian u32,
       then the line as a pascal string. */
    p->whole = logReadBytes(p->hdr, 6) == 6;
    break;
  case log_ScnAnnounce:
    /* destTeam, destPlayer, the ticks as a big-endian u16, then the line as
       a pascal string, then for a line with a position its two bytes,
       across and down. Only the framed length says whether they are there;
       they are read after the line, below. */
  case log_ScnMarker:
    /* id, kind, destTeam, destPlayer, then the placement as a pascal blob of
       x, y, slot and colour. */
    p->whole = logReadBytes(p->hdr, 4) == 4;
    break;
  case log_TeamSet:
    /* slot, then the team: two bytes and nothing after them. */
    p->whole = logReadBytes(p->hdr, 2) == 2;
    return;
  default:
    return;
  }
  p->whole = logReadBytes(&len, 1) == 1 && p->whole;
  if (len > 0) {
    p->whole = logReadBytes(p->data, len) == (int)len && p->whole;
  }
  p->len = len;
  /* The position bytes ride after the line when the frame holds two more
     bytes than the header, the length byte and the line. Anything past
     them is a later build's and is left for the framed length to skip. */
  if (code == log_ScnAnnounce && p->whole && len > 0 &&
      frameLen >= 4u + 1u + (unsigned)len + 2u) {
    p->hasPos = logReadBytes(p->pos, 2) == 2;
  }
}

/* The key a payload fills, or -1 when it fails a check. Playback and the
 * load walk both ask this, so a record the walk indexes is one playback
 * would have applied. A clear — an empty list, an empty line, the clear
 * kind of marker — is a record for its key like any other. */
static int lv_presCheck(const LvPresPayload *p) {
  const BYTE *h = p->hdr;
  int         row;

  if (!p->whole) {
    return -1;
  }
  switch (p->code) {
  case log_ScnPanel:
    /* Panel 0, the in-game square, is the only panel there is. The high
       four bits say which script of the round's list drew it
       (SCN_PANEL_WIRE_OWNER); this viewer keeps one list per audience and
       shows whichever script wrote to it last, as the recording played. */
    row = lv_presPanelRow(h[1], h[2]);
    if (SCN_PANEL_WIRE_ID(h[0]) != 0 || row < 0 || p->len > SCN_PANEL_MAX) {
      return -1;
    }
    if (scnPanelParse(p->data, (uint16_t)p->len, &s_presPanelScratch) !=
        SCN_PANEL_OK) {
      return -1;
    }
    return LV_PRES_KEY_PANEL + row;
  case log_ScnScore:
    if (p->len > LV_PRES_LABEL_LEN - 1) {
      return -1;
    }
    if (h[0] == SCN_SCORE_KIND_PLAYER && h[1] < MAX_TANKS) {
      return LV_PRES_KEY_PLAYER_SCORE + h[1];
    }
    if (h[0] == SCN_SCORE_KIND_TEAM && h[1] >= 1 && h[1] < LV_PRES_TEAMS) {
      return LV_PRES_KEY_TEAM_SCORE + h[1] - 1;
    }
    return -1;
  case log_ScnAnnounce:
    if (!lv_presDestValid(h[0], h[1]) || p->len > LV_PRES_ANNOUNCE_MAX) {
      return -1;
    }
    return LV_PRES_KEY_ANNOUNCE;
  case log_ScnMarker:
    /* The clear kind reads none of the placement but is held to the same
       checks, since the server writes all four bytes whatever the kind. */
    if (h[0] >= SCN_MARKERS_MAX || h[1] > SCN_MARKER_KIND_CLEAR ||
        p->len != 4 || !lv_presDestValid(h[2], h[3]) ||
        p->data[3] >= SCN_PANEL_COLOURS) {
      return -1;
    }
    if (h[1] == SCN_MARKER_KIND_FOLLOW && p->data[2] >= MAX_TANKS) {
      return -1;
    }
    return LV_PRES_KEY_MARKER + h[0];
  case log_TeamSet:
    /* A slot, and a team from 0 (none) to 15. */
    if (h[0] >= MAX_TANKS || h[1] >= LV_PRES_TEAMS) {
      return -1;
    }
    return LV_PRES_KEY_SLOT_TEAM + h[0];
  case log_ScnStatus:
    row = lv_presPanelRow(h[0], h[1]);
    if (row < 0 || p->len > LV_PRES_ANNOUNCE_MAX) {
      return -1;
    }
    return LV_PRES_KEY_STATUS + row;
  default:
    return -1;
  }
}

/* Store a payload lv_presCheck gave key for, as at time ms. Makes no checks
 * of its own: every payload that reaches it has passed them, either just now
 * or when the load walk indexed it. */
static void lv_presApply(const LvPresPayload *p, int key, uint32_t ms) {
  const BYTE *h = p->hdr;

  switch (p->code) {
  case log_ScnPanel: {
    LvPresPanelRow *row = &g_lv->pres.panels[key - LV_PRES_KEY_PANEL];
    /* A clear is a write too: it replaces whatever an older row showed. */
    row->written = TRUE;
    row->ms      = ms;
    if (p->len == 0) {
      row->set = FALSE;
      row->len = 0;
      return;
    }
    row->set = TRUE;
    row->len = (uint16_t)p->len;
    memcpy(row->bytes, p->data, p->len);
    return;
  }
  case log_ScnScore: {
    LvPresScore *row = (key < LV_PRES_KEY_TEAM_SCORE)
        ? &g_lv->pres.playerScores[key - LV_PRES_KEY_PLAYER_SCORE]
        : &g_lv->pres.teamScores[key - LV_PRES_KEY_TEAM_SCORE + 1];
    memset(row, 0, sizeof(*row));
    row->valid = TRUE;
    row->score = (int32_t)(((uint32_t)h[2] << 24) | ((uint32_t)h[3] << 16) |
                           ((uint32_t)h[4] << 8)  | (uint32_t)h[5]);
    memcpy(row->label, p->data, p->len);
    return;
  }
  case log_ScnAnnounce: {
    /* A text length of 0 is the clear, and its ticks are not read. */
    LvPresAnnounce *a = &g_lv->pres.announce;
    memset(a, 0, sizeof(*a));
    if (p->len == 0) {
      return;
    }
    a->set        = TRUE;
    a->ms         = ms;
    a->ticks      = (uint16_t)(((unsigned)h[2] << 8) | h[3]);
    a->destTeam   = h[0];
    a->destPlayer = h[1];
    if (p->hasPos) {
      /* A byte past the max reads as the max, as the game reads one. */
      a->hasPos = TRUE;
      a->posX   = (p->pos[0] > SCN_ANNOUNCE_POS_MAX)
                      ? (BYTE)SCN_ANNOUNCE_POS_MAX : p->pos[0];
      a->posY   = (p->pos[1] > SCN_ANNOUNCE_POS_MAX)
                      ? (BYTE)SCN_ANNOUNCE_POS_MAX : p->pos[1];
    }
    memcpy(a->text, p->data, p->len);
    return;
  }
  case log_ScnMarker: {
    LvPresMarker *m = &g_lv->pres.markers[key - LV_PRES_KEY_MARKER];
    memset(m, 0, sizeof(*m));
    if (h[1] == SCN_MARKER_KIND_CLEAR) {
      return;
    }
    m->set        = TRUE;
    m->kind       = h[1];
    m->destTeam   = h[2];
    m->destPlayer = h[3];
    m->x          = p->data[0];
    m->y          = p->data[1];
    m->slot       = p->data[2];
    m->colour     = p->data[3];
    return;
  }
  case log_TeamSet: {
    BYTE slot = (BYTE)(key - LV_PRES_KEY_SLOT_TEAM);
    g_lv->pres.team[slot]      = h[1];
    g_lv->pres.teamKnown[slot] = TRUE;
    return;
  }
  case log_ScnStatus: {
    /* A clear is a write too, as a panel row's is: it replaces whatever an
       older row showed. */
    LvPresStatus *s = &g_lv->pres.status[key - LV_PRES_KEY_STATUS];
    memset(s, 0, sizeof(*s));
    s->written = TRUE;
    s->ms      = ms;
    s->endsAt  = SCN_STATUS_NO_COUNTDOWN;
    if (p->len == 0) {
      return;
    }
    s->set    = TRUE;
    s->endsAt = ((uint32_t)h[2] << 24) | ((uint32_t)h[3] << 16) |
                ((uint32_t)h[4] << 8)  | (uint32_t)h[5];
    memcpy(s->text, p->data, p->len);
    return;
  }
  default:
    return;
  }
}

/* Read one of the four records from the reader's position and store what it
 * says, as at time ms, if it passes its checks. What playback runs. Answers
 * the key it stored under, or -1 for a record that failed; s_presPayload
 * still holds what was read. */
static int lv_presReadRecord(BYTE code, unsigned frameLen, uint32_t ms) {
  int key;

  lv_presReadPayload(code, frameLen, &s_presPayload);
  key = lv_presCheck(&s_presPayload);
  if (key >= 0) {
    lv_presApply(&s_presPayload, key, ms);
  }
  return key;
}

/* Post an announcement playback has just stored to the newswire, labelled
 * with who it went to when that was not everyone. The viewer watches every
 * player at once, so every announcement is posted whatever its destination.
 * The message step only: a rebuild stores announcements without it, so a
 * seek never posts one twice. A clear posts nothing.
 *
 * The line is the script's own bytes, up to LV_PRES_ANNOUNCE_MAX of them,
 * split across the three string arguments since each holds 63. */
static void lv_presPostAnnounce(const LvPresPayload *p) {
  const BYTE *h = p->hdr;
  char        text[LV_PRES_ANNOUNCE_MAX + 1];
  size_t      len;
  size_t      part = LANG_MSGARG_STRING_LEN - 1;
  MessageArgs args = {0};
  langid      body = STR_LV_SCN_ANNOUNCE;

  if (p->code != log_ScnAnnounce || p->len == 0) {
    return;
  }
  len = (p->len > LV_PRES_ANNOUNCE_MAX) ? LV_PRES_ANNOUNCE_MAX : p->len;
  memcpy(text, p->data, len);
  text[len] = '\0';
  snprintf(args.string1, sizeof(args.string1), "%.*s",
           (int)(len < part ? len : part), text);
  if (len > part) {
    size_t rest = len - part;
    snprintf(args.string2, sizeof(args.string2), "%.*s",
             (int)(rest < part ? rest : part), text + part);
  }
  if (len > 2 * part) {
    snprintf(args.string3, sizeof(args.string3), "%s", text + 2 * part);
  }

  /* A slot wins over a team, the way the panel rows are picked. */
  if (h[1] != 0xFF) {
    char name[PLAYER_NAME_LEN];
    name[0] = '\0';
    if (lv_playersIsInUse(h[1])) {
      lv_playersGetPlayerName(h[1], name, sizeof(name));
    } else if (!lv_screenGetLoggedPlayerName(h[1], name, sizeof(name))) {
      MessageArgs slotArgs = {0};
      slotArgs.number = h[1];
      snprintf(name, sizeof(name), "%s",
               langGetTextFmt(STR_LV_INFO_SCORE_SLOT, &slotArgs));
    }
    snprintf(args.playerName, sizeof(args.playerName), "%s", name);
    body = STR_LV_SCN_ANNOUNCE_TO;
  } else if (h[0] != 0) {
    MessageArgs teamArgs = {0};
    teamArgs.number = h[0];
    snprintf(args.playerName, sizeof(args.playerName), "%s",
             langGetTextFmt(STR_DLGLOBBY_TEAM_HEADER, &teamArgs));
    body = STR_LV_SCN_ANNOUNCE_TO;
  }
  lv_messageAdd(LV_EVK_GAME, newsWireMessage, MESSAGE_NEWSWIRE, body, &args);
}

/* Store the team a log_TeamSet playback has already read, as at time ms, if
 * it passes the checks the walk makes, and answer the key it stored under or
 * -1. The record's bytes are read and its newswire line posted by playback's
 * own case; this is the store step only, the same one a rebuild takes. */
static int lv_presStoreTeam(BYTE slot, BYTE team, uint32_t ms) {
  int key;

  memset(s_presPayload.hdr, 0, sizeof(s_presPayload.hdr));
  s_presPayload.code   = log_TeamSet;
  s_presPayload.whole  = TRUE;
  s_presPayload.len    = 0;
  s_presPayload.hdr[0] = slot;
  s_presPayload.hdr[1] = team;
  key = lv_presCheck(&s_presPayload);
  if (key >= 0) {
    lv_presApply(&s_presPayload, key, ms);
  }
  return key;
}

bool lv_screenGetSlotTeam(BYTE slot, BYTE *team) {
  if (g_lv == NULL || slot >= MAX_TANKS || !g_lv->pres.teamKnown[slot]) {
    return FALSE;
  }
  if (team != NULL) {
    *team = g_lv->pres.team[slot];
  }
  return TRUE;
}

BYTE lv_screenFollowedSlot(void) {
  if (g_lv == NULL) {
    return NEUTRAL;
  }
  return g_lv->gameView ? g_lv->cameraSlot : lv_playersGetSelf();
}

const LvPresPanelRow *lv_screenChoosePanelRow(const LvPresPanelRow *everyone,
                                              const LvPresPanelRow *team,
                                              const LvPresPanelRow *slot) {
  /* In the order a tie goes: a later candidate wins only on a greater ms. */
  const LvPresPanelRow *order[3];
  const LvPresPanelRow *best = NULL;
  int                   i;

  order[0] = slot;
  order[1] = team;
  order[2] = everyone;
  for (i = 0; i < 3; i++) {
    const LvPresPanelRow *row = order[i];
    if (row == NULL || !row->written) {
      continue;
    }
    if (best == NULL || row->ms > best->ms) {
      best = row;
    }
  }
  return (best != NULL && best->set) ? best : NULL;
}

const LvPresPanelRow *lv_screenFollowedPanelRow(void) {
  const LvPresPanelRow *teamRow = NULL;
  const LvPresPanelRow *slotRow = NULL;
  BYTE                  slot;
  BYTE                  team;

  if (g_lv == NULL) {
    return NULL;
  }
  slot = lv_screenFollowedSlot();
  if (slot < MAX_TANKS) {
    slotRow = lv_screenGetPanelRow(0, slot);
    /* Team 0 is no team, whose row is the everyone row. */
    if (lv_screenGetSlotTeam(slot, &team) && team != 0) {
      teamRow = lv_screenGetPanelRow(team, 0xFF);
    }
  }
  return lv_screenChoosePanelRow(lv_screenGetPanelRow(0, 0xFF), teamRow,
                                 slotRow);
}

bool lv_screenMarkerVisible(const LvPresMarker *m, BYTE followedSlot) {
  BYTE team;

  if (m == NULL || !m->set) {
    return FALSE;
  }
  /* A slot wins over a team, the way the panel rows are picked. */
  if (m->destPlayer != 0xFF) {
    return followedSlot < MAX_TANKS && m->destPlayer == followedSlot;
  }
  if (m->destTeam != 0) {
    return followedSlot < MAX_TANKS &&
           lv_screenGetSlotTeam(followedSlot, &team) && team == m->destTeam;
  }
  return TRUE;
}

bool lv_screenMarkerPlace(BYTE id, BYTE *mx, BYTE *my, BYTE *colour) {
  const LvPresMarker *m = lv_screenGetMarker(id);
  BYTE x, y;

  if (m == NULL || !lv_screenMarkerVisible(m, lv_screenFollowedSlot())) {
    return FALSE;
  }
  if (m->kind == SCN_MARKER_KIND_FOLLOW) {
    /* The square of the tank the viewer draws for that slot: the same test
       lv_playersMakeScreenTanks makes, so a marker rides a tank that is on
       the map and nothing else. */
    BYTE px, py, frame;
    bool onBoat;

    if (m->slot >= MAX_TANKS || !lv_playersIsInUse(m->slot)) {
      return FALSE;
    }
    lv_playersGetTankDetails(m->slot, &x, &y, &px, &py, &frame, &onBoat);
    if (x == 0 && y == 0 && px == 0 && py == 0) {
      return FALSE;
    }
  } else {
    x = m->x;
    y = m->y;
  }
  if (mx != NULL) *mx = x;
  if (my != NULL) *my = y;
  if (colour != NULL) *colour = m->colour;
  return TRUE;
}

const LvPresPanelRow *lv_screenGetPanelRow(BYTE destTeam, BYTE destPlayer) {
  int index;

  if (g_lv == NULL) {
    return NULL;
  }
  index = lv_presPanelRow(destTeam, destPlayer);
  return (index < 0) ? NULL : &g_lv->pres.panels[index];
}

const LvPresScore *lv_screenGetScore(BYTE kind, BYTE target) {
  if (g_lv == NULL) {
    return NULL;
  }
  if (kind == SCN_SCORE_KIND_PLAYER && target < MAX_TANKS) {
    return &g_lv->pres.playerScores[target];
  }
  if (kind == SCN_SCORE_KIND_TEAM && target >= 1 && target < LV_PRES_TEAMS) {
    return &g_lv->pres.teamScores[target];
  }
  return NULL;
}

const LvPresStatus *lv_screenGetStatusRow(BYTE destTeam, BYTE destPlayer) {
  int index;

  if (g_lv == NULL) {
    return NULL;
  }
  index = lv_presPanelRow(destTeam, destPlayer);
  return (index < 0) ? NULL : &g_lv->pres.status[index];
}

const LvPresStatus *lv_screenFollowedStatus(void) {
  const LvPresStatus *order[3];
  const LvPresStatus *best = NULL;
  BYTE                slot;
  BYTE                team;
  int                 i;

  if (g_lv == NULL) {
    return NULL;
  }
  /* The slot's row, the team's, then everyone's: the order a tie goes, so a
     later candidate wins only on a greater ms, as lv_screenChoosePanelRow
     picks a panel row. */
  order[0] = NULL;
  order[1] = NULL;
  order[2] = lv_screenGetStatusRow(0, 0xFF);
  slot = lv_screenFollowedSlot();
  if (slot < MAX_TANKS) {
    order[0] = lv_screenGetStatusRow(0, slot);
    /* Team 0 is no team, whose row is the everyone row. */
    if (lv_screenGetSlotTeam(slot, &team) && team != 0) {
      order[1] = lv_screenGetStatusRow(team, 0xFF);
    }
  }
  for (i = 0; i < 3; i++) {
    const LvPresStatus *row = order[i];
    if (row == NULL || !row->written) {
      continue;
    }
    if (best == NULL || row->ms > best->ms) {
      best = row;
    }
  }
  return (best != NULL && best->set) ? best : NULL;
}

const LvPresAnnounce *lv_screenGetAnnounce(void) {
  return (g_lv == NULL) ? NULL : &g_lv->pres.announce;
}

const LvPresMarker *lv_screenGetMarker(BYTE id) {
  if (g_lv == NULL || id >= SCN_MARKERS_MAX) {
    return NULL;
  }
  return &g_lv->pres.markers[id];
}

/* --- Server tick ------------------------------------------------------
 * A scenario counts time in the server's game tick, a hundred a second and
 * reset each round. The recording states that tick in log_ServerTick records,
 * one at the round's first entry and one at every entry that carries a
 * snapshot. Each is kept as an anchor: the playback time it landed at, the
 * writer ticks counted up to it and the server tick it carries.
 * lv_screenServerTickAt answers any other time from the last anchor at or
 * before it.
 *
 * Playback time is not a count of the server's log entries, so the answer
 * cannot come from the ms alone. The server writes one entry every other game
 * tick — one writer tick — and the decoder spends 20 ms on every record it
 * reads, so a LOG_NOEVENTS run, a snapshot and the entity-mask block each
 * cost playback 20 ms more than the writer ticks behind them. What is counted
 * instead is writer ticks, kept as spans: from span.ms the count is span.wt,
 * rising by one every 20 ms for span.run steps. The server tick at ms is the
 * anchor's tick + 2 × (writer ticks at ms − writer ticks at the anchor).
 *
 * How a loaded file's records count, by what log.c writes:
 *   LOG_NOEVENTS n / _LONG   n, one on each of the n waiting steps
 *   LOG_EVENT / _LONG        1, the block logWriteTick wrote for its tick
 *   LOG_SNAPSHOT             0
 *   the entity-mask block    0: an event block holding log_EntityMasks,
 *                            which only logWriteEntityMasks writes, straight
 *                            after a snapshot
 *   the snapshot's flush     0: logWriteSnapshot writes the events its tick
 *                            has queued so far as a block of their own ahead
 *                            of the snapshot, and the tick itself is counted
 *                            later, by logWriteTick
 *
 * The flush is the one block the bytes cannot name. It is the block straight
 * before a snapshot, but so is the previous tick's own block when the
 * snapshot's tick had queued nothing, and the two are written alike. It is
 * counted as a flush, the usual case in a round where anything moves, and the
 * anchor after the snapshot settles it: two anchors say how many writer ticks
 * passed between them, and a count one short means the block was the previous
 * tick's own, so the tick is put back from that block on. A block holding
 * log_ServerTick is never a flush, since the record is queued after its
 * tick's snapshot.
 *
 * A live feed has no walk. Its records come from the spectator ring, one per
 * writer tick — an event block, a LOG_NOEVENTS 1 or a keyframe snapshot — so
 * each counts one, and playback adds them the first time it reads them. A
 * seek back replays records the spans already cover and adds nothing, and
 * every snapshot a seek can restore from was read on the way in, so the spans
 * cover everything behind the playhead and stay exact.
 *
 * Every field comes from a file anyone could have written: a record of the
 * wrong length is consumed and ignored. */

/* Playback time per record the decoder reads. */
#define LV_WT_STEP_MS               20u

/* Most anchors kept. One per written snapshot, which is every 250 game ticks
   or 2.5 s, so this is over five and a half hours of round. */
#define LV_SERVER_TICK_ANCHORS_MAX  8192

/* Most spans kept. A round where something moves every tick needs about
   three per snapshot; the most a file can ask for is one per LOG_NOEVENTS,
   which with events and empty ticks alternating is one per two writer ticks,
   so this is nearly three hours of round at worst. Twelve bytes each. */
#define LV_WRITER_TICK_SPANS_MAX    262144

typedef struct {
  uint32_t ms;    /* playback time the span starts at */
  uint32_t wt;    /* writer ticks counted at ms */
  uint32_t run;   /* steps of one per 20 ms after ms */
} LvWtSpan;

typedef struct {
  uint32_t ms;    /* playback time the record landed at */
  uint32_t wt;    /* writer ticks counted at ms */
  uint32_t tick;  /* the server tick it carries */
} LvTickAnchor;

static LvWtSpan     *s_wtSpans            = NULL;
static int           s_wtSpanCount        = 0;
static int           s_wtSpanCap          = 0;
static bool          s_wtTruncated        = FALSE;
/* Whether any record has been counted, and the time of the last one. Playback
   on a live feed counts only past it. */
static bool          s_wtAny              = FALSE;
static uint32_t      s_wtLastMs           = 0;
/* Set once the load walk has filled the spans and anchors, so playback adds
   nothing to either. A live feed has no walk. */
static bool          s_wtWalked           = FALSE;
/* The last record was an event block that a snapshot straight after it would
   make a flush: the spans as they stood before it, to put back. */
static bool          s_wtUndoValid        = FALSE;
static int           s_wtUndoCount        = 0;
static LvWtSpan      s_wtUndoLast;
static uint32_t      s_wtUndoMs           = 0;
/* The flushes counted since the last anchor, and the span of the first. */
static int           s_wtFlushCount       = 0;
static int           s_wtFlushSpan        = -1;

static LvTickAnchor *s_tickAnchors        = NULL;
static int           s_tickAnchorCount    = 0;
static int           s_tickAnchorCap      = 0;
static bool          s_tickAnchorsTruncated = FALSE;

/* The anchor list could not take an anchor. Says so once per recording:
 * past the last anchor it holds, the tick is counted on from that one. */
static void lv_tickAnchorsTruncate(void) {
  if (!s_tickAnchorsTruncated) {
    WB_LOG_WARN(WB_LOG_CAT_LOGVIEWER,
                "server tick anchors are full at %d; later ticks are counted "
                "from the last of them", s_tickAnchorCount);
  }
  s_tickAnchorsTruncated = TRUE;
}

/* Drop the spans and the anchors, as every load and close does. The lag
   records ride the same walk and go with them. */
static void lv_serverTickReset(void) {
  lv_lagReset();
  free(s_wtSpans);
  s_wtSpans              = NULL;
  s_wtSpanCount          = 0;
  s_wtSpanCap            = 0;
  s_wtTruncated          = FALSE;
  s_wtAny                = FALSE;
  s_wtLastMs             = 0;
  s_wtWalked             = FALSE;
  s_wtUndoValid          = FALSE;
  s_wtUndoCount          = 0;
  s_wtUndoMs             = 0;
  s_wtFlushCount         = 0;
  s_wtFlushSpan          = -1;
  free(s_tickAnchors);
  s_tickAnchors          = NULL;
  s_tickAnchorCount      = 0;
  s_tickAnchorCap        = 0;
  s_tickAnchorsTruncated = FALSE;
}

/* Writer ticks at ms by one span. */
static uint32_t lv_wtSpanAt(const LvWtSpan *s, uint32_t ms) {
  uint32_t steps;

  if (ms <= s->ms) {
    return s->wt;
  }
  steps = (ms - s->ms) / LV_WT_STEP_MS;
  if (steps > s->run) {
    steps = s->run;
  }
  return s->wt + steps;
}

/* Writer ticks counted by playback time ms: 0 before the first span. Past the
   end of a list that ran out of room, the count goes on at one per 20 ms, the
   rate playback time alone would give. */
static uint32_t lv_wtAt(uint32_t ms) {
  int             lo    = 0;
  int             hi    = s_wtSpanCount - 1;
  int             found = -1;
  const LvWtSpan *s;

  while (lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    if (s_wtSpans[mid].ms <= ms) {
      found = mid;
      lo    = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (found < 0) {
    return 0;
  }
  s = &s_wtSpans[found];
  if (s_wtTruncated && found == s_wtSpanCount - 1) {
    uint32_t end = s->ms + s->run * LV_WT_STEP_MS;
    if (ms > end) {
      return s->wt + s->run + (ms - end) / LV_WT_STEP_MS;
    }
  }
  return lv_wtSpanAt(s, ms);
}

/* Add a span, growing the list as needed. A full list, or one that cannot
   grow, keeps what it has and sets the truncated flag. */
static bool lv_wtPush(uint32_t ms, uint32_t wt, uint32_t run) {
  if (s_wtTruncated) {
    return FALSE;
  }
  if (s_wtSpanCount >= s_wtSpanCap) {
    int       cap = (s_wtSpanCap == 0) ? 256 : s_wtSpanCap * 2;
    LvWtSpan *grown;

    if (cap > LV_WRITER_TICK_SPANS_MAX) {
      cap = LV_WRITER_TICK_SPANS_MAX;
    }
    if (cap <= s_wtSpanCount) {
      s_wtTruncated = TRUE;
      return FALSE;
    }
    grown = (LvWtSpan *)realloc(s_wtSpans, (size_t)cap * sizeof(*grown));
    if (grown == NULL) {
      s_wtTruncated = TRUE;
      return FALSE;
    }
    s_wtSpans   = grown;
    s_wtSpanCap = cap;
  }
  s_wtSpans[s_wtSpanCount].ms  = ms;
  s_wtSpans[s_wtSpanCount].wt  = wt;
  s_wtSpans[s_wtSpanCount].run = run;
  s_wtSpanCount++;
  return TRUE;
}

/* A LOG_NOEVENTS run of n read at ms: no tick on the reading step, then one
   on each of the n waiting steps. */
static void lv_wtCountWait(uint32_t ms, uint32_t n) {
  s_wtUndoValid = FALSE;
  lv_wtPush(ms, lv_wtAt(ms), n);
  s_wtAny    = TRUE;
  s_wtLastMs = ms;
}

/* One writer tick at ms. mayBeFlush keeps what is needed to take it back if
   a snapshot is the next record. A tick 20 ms after the end of the last span
   carries that span on. */
static void lv_wtCountTick(uint32_t ms, bool mayBeFlush) {
  LvWtSpan *last = (s_wtSpanCount > 0) ? &s_wtSpans[s_wtSpanCount - 1] : NULL;
  uint32_t  before = lv_wtAt(ms);

  s_wtUndoValid = mayBeFlush;
  if (mayBeFlush) {
    s_wtUndoCount = s_wtSpanCount;
    if (last != NULL) {
      s_wtUndoLast = *last;
    }
    s_wtUndoMs = ms;
  }
  if (last != NULL && ms == last->ms + (last->run + 1u) * LV_WT_STEP_MS) {
    last->run++;
  } else {
    lv_wtPush(ms, before + 1u, 0);
  }
  s_wtAny    = TRUE;
  s_wtLastMs = ms;
}

/* A snapshot in a loaded file. It counts nothing, and the event block
   straight before it, if there was one that could be, becomes the
   snapshot's flush: its tick is taken back and a flat span marks where it
   stood, for the next anchor to put the tick back from if it was not. */
static void lv_wtCountFileSnapshot(void) {
  if (s_wtUndoValid) {
    s_wtSpanCount = s_wtUndoCount;
    if (s_wtSpanCount > 0) {
      s_wtSpans[s_wtSpanCount - 1] = s_wtUndoLast;
    }
    if (lv_wtPush(s_wtUndoMs, lv_wtAt(s_wtUndoMs), 0)) {
      if (s_wtFlushCount == 0) {
        s_wtFlushSpan = s_wtSpanCount - 1;
      }
      s_wtFlushCount++;
    }
  }
  s_wtUndoValid = FALSE;
}

/* Add an anchor at ms. One per time: a second record at a time already held,
   or one at or before the last anchor, which is what a seek back on a live
   feed replays, adds nothing. settleFlush lets the loaded file's walk put a
   flush's tick back, as the section comment above describes. A full list
   keeps what it has and sets the truncated flag. */
static void lv_tickAnchorAdd(uint32_t ms, uint32_t tick, bool settleFlush) {
  LvTickAnchor *prev = (s_tickAnchorCount > 0)
                           ? &s_tickAnchors[s_tickAnchorCount - 1] : NULL;
  uint32_t      wt;

  if (prev != NULL && prev->ms >= ms) {
    return;
  }
  wt = lv_wtAt(ms);
  /* Only within one round's run of ticks, and only when there is exactly one
     flush to blame: the writer puts an anchor after every snapshot, so a
     well-formed file never has two between anchors. */
  if (settleFlush && prev != NULL && tick >= prev->tick && wt >= prev->wt &&
      s_wtFlushCount == 1 && s_wtFlushSpan >= 0 &&
      s_wtFlushSpan < s_wtSpanCount &&
      (wt - prev->wt) + 1u == (tick - prev->tick) / 2u) {
    int i;
    for (i = s_wtFlushSpan; i < s_wtSpanCount; i++) {
      s_wtSpans[i].wt++;
    }
    wt++;
  }
  s_wtFlushCount = 0;
  s_wtFlushSpan  = -1;

  if (s_tickAnchorCount >= s_tickAnchorCap) {
    int           cap = (s_tickAnchorCap == 0) ? 64 : s_tickAnchorCap * 2;
    LvTickAnchor *grown;

    if (cap > LV_SERVER_TICK_ANCHORS_MAX) {
      cap = LV_SERVER_TICK_ANCHORS_MAX;
    }
    if (cap <= s_tickAnchorCount) {
      lv_tickAnchorsTruncate();
      return;
    }
    grown = (LvTickAnchor *)realloc(s_tickAnchors,
                                    (size_t)cap * sizeof(*grown));
    if (grown == NULL) {
      lv_tickAnchorsTruncate();
      return;
    }
    s_tickAnchors   = grown;
    s_tickAnchorCap = cap;
  }
  s_tickAnchors[s_tickAnchorCount].ms   = ms;
  s_tickAnchors[s_tickAnchorCount].wt   = wt;
  s_tickAnchors[s_tickAnchorCount].tick = tick;
  s_tickAnchorCount++;
}

/* Whether playback on a live feed should count the record it has just read:
   no walk ran, and the record lies past everything counted so far. */
static bool lv_wtLiveCounts(void) {
  return !s_wtWalked && (!s_wtAny || g_lv->timeRunning > s_wtLastMs);
}

uint32_t lv_screenServerTickAt(uint32_t ms) {
  int                 lo    = 0;
  int                 hi    = s_tickAnchorCount - 1;
  int                 found = -1;
  const LvTickAnchor *a;
  uint32_t            wt;
  uint32_t            back;

  if (s_tickAnchorCount == 0) {
    /* No anchors: a recording made before log_ServerTick existed, or a live
       feed that has not reached its first one. Two ticks per 20 ms of
       playback, which is the server's clock only as far as playback time
       and the log's entries agree. */
    return ms / 10u;
  }
  while (lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    if (s_tickAnchors[mid].ms <= ms) {
      found = mid;
      lo    = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  wt = lv_wtAt(ms);
  if (found >= 0) {
    a = &s_tickAnchors[found];
    return (wt >= a->wt) ? a->tick + 2u * (wt - a->wt) : a->tick;
  }
  /* Before the first anchor: count back from it, and not below 0. */
  a    = &s_tickAnchors[0];
  back = (a->wt > wt) ? 2u * (a->wt - wt) : 0u;
  return (a->tick > back) ? a->tick - back : 0u;
}

bool lv_screenHasServerTick(void) {
  return s_tickAnchorCount > 0;
}

/* --- The times each builder was away -----------------------------------
 * The marker over a tank (Options > Tank Builder Status) and the Tank panel
 * count down to the tick a new builder is in the tank. The game has no fixed
 * time for that: the new builder flies in from a start square and then walks
 * to the tank, so the only exact answer is in the log, later than the death.
 * The load plays the whole log once, and fills this table on
 * the way: for each player, each stretch from a builder's death to the tick
 * the log stops naming a place for the new one (he is in the tank). A seek
 * does not touch it; it is by time. With no table (a live feed, a viewer
 * that does not scan) the time is estimated instead. */
static struct {
  LvBuilderTrip *item;
  int            count;
  int            cap;
  LvBuilderTrack track;
} s_builderTrips[MAX_TANKS];
static bool s_builderTripsKnown = FALSE;

static void lv_builderTripsReset(void) {
  int i;
  for (i = 0; i < MAX_TANKS; i++) {
    free(s_builderTrips[i].item);
    memset(&s_builderTrips[i], 0, sizeof(s_builderTrips[i]));
  }
  s_builderTripsKnown = FALSE;
}

static void lv_builderTripsAdd(int slot, const LvBuilderTrip *trip) {
  if (s_builderTrips[slot].count == s_builderTrips[slot].cap) {
    int            cap  = (s_builderTrips[slot].cap > 0) ? s_builderTrips[slot].cap * 2 : 16;
    LvBuilderTrip *item = (LvBuilderTrip *) realloc(s_builderTrips[slot].item,
                                                    (size_t) cap * sizeof(LvBuilderTrip));
    if (item == NULL) {
      return;
    }
    s_builderTrips[slot].item = item;
    s_builderTrips[slot].cap  = cap;
  }
  s_builderTrips[slot].item[s_builderTrips[slot].count++] = *trip;
}

/* A player left with his builder away: the builder never came back, so the
   trip is dropped. Without this the empty slot read as a builder in the
   tank, and the trip ended in the tick the player left. */
static void lv_builderTripsPlayerLeft(int slot) {
  if (slot < 0 || slot >= MAX_TANKS) return;
  s_builderTrips[slot].track.open = false;
}

/* One tick of the load play stage or the text dump: every builder's state as the tick left it. */
static void lv_builderTripsScanTick(void) {
  int i;
  for (i = 0; i < MAX_TANKS; i++) {
    bool          isOut = FALSE, isDead = FALSE;
    LvBuilderTrip done;
    if (lv_playersIsInUse((BYTE) i) == FALSE) {
      /* A slot a snapshot emptied, too. */
      lv_builderTripsPlayerLeft(i);
      continue;
    }
    lv_playersGetLgmStatus((BYTE) i, &isOut, &isDead);
    if (lvBuilderTrackTick(&s_builderTrips[i].track, g_lv->timeRunning,
                           isOut != FALSE, isDead != FALSE, &done)) {
      lv_builderTripsAdd(i, &done);
    }
  }
}

/* The end of the scan: a builder still away has a trip with no end. */
static void lv_builderTripsScanEnd(void) {
  int i;
  for (i = 0; i < MAX_TANKS; i++) {
    LvBuilderTrip done;
    if (lvBuilderTrackEnd(&s_builderTrips[i].track, &done)) {
      lv_builderTripsAdd(i, &done);
    }
  }
  s_builderTripsKnown = TRUE;
}

int lv_screenBuilderTripsKnown(void) {
  return s_builderTripsKnown ? 1 : 0;
}

int lv_screenBuilderAwayMs(int slot, uint32_t deathMs, uint32_t *awayMs) {
  if (s_builderTripsKnown == FALSE || slot < 0 || slot >= MAX_TANKS) {
    return 0;
  }
  return lvBuilderTripAway(s_builderTrips[slot].item, s_builderTrips[slot].count,
                           deathMs, awayMs) ? 1 : 0;
}

int lv_screenBuilderReturn(int slot, long *remainMs, int *approx) {
  bool isOut = FALSE, isDead = FALSE;
  long remain = 0;

  if (g_lv == NULL || g_lv->logLoaded == FALSE || slot < 0 || slot >= MAX_TANKS) {
    return 0;
  }
  lv_playersGetLgmStatus((BYTE) slot, &isOut, &isDead);
  if (isOut == FALSE && isDead == FALSE) {
    return 0;
  }
  if (s_builderTripsKnown &&
      lvBuilderTripRemaining(s_builderTrips[slot].item, s_builderTrips[slot].count,
                             g_lv->timeRunning, &remain)) {
    if (remainMs != NULL) *remainMs = remain;
    if (approx != NULL) *approx = 0;
    return 1;
  }
  if (isDead != FALSE && isOut != FALSE) {
    /* No table, or the log ends before he is back: the game's own rule for
       the flight. He flies straight to where the tank was when the builder
       died, which the log does not say; where the tank is now stands in. */
    BYTE lx = 0, ly = 0, lpx = 0, lpy = 0, lframe = 0;
    BYTE tx = 0, ty = 0, tpx = 0, tpy = 0, tframe = 0;
    bool onBoat = FALSE;
    long manX, manY;
    lv_playersGetLgmDetails((BYTE) slot, &lx, &ly, &lpx, &lpy, &lframe);
    lv_playersGetTankDetails((BYTE) slot, &tx, &ty, &tpx, &tpy, &tframe, &onBoat);
    /* On the parachute frame the log holds where his picture is drawn, half
       a square up and left of him. In the tick of the death the place is
       still the one he walked to, which needs nothing added. */
    if (lframe == LGM_HELICOPTER_FRAME) {
      manX = (long) lvBuilderFlyingWorld(lx, lpx);
      manY = (long) lvBuilderFlyingWorld(ly, lpy);
    } else {
      manX = (long) lvBuilderWorld(lx, lpx);
      manY = (long) lvBuilderWorld(ly, lpy);
    }
    remain = lvBuilderFlightMs(
        (long) lvBuilderWorld(tx, tpx) - manX,
        (long) lvBuilderWorld(ty, tpy) - manY,
        /* Not made a whole number: the rule is a float. Held inside the
           rule's range, so a speed the game would never have run on is not
           divided by. */
        lv_rulesClampToRange(SIM_RULE_lgm_helicopter_speed,
                             lv_screenRuleValueAt(SIM_RULE_lgm_helicopter_speed,
                                                  g_lv->timeRunning)),
        lv_rulesClampInt(lv_screenRuleValueAt(SIM_RULE_lgm_arrive_tolerance,
                                              g_lv->timeRunning), 0, 4096));
    if (remainMs != NULL) *remainMs = remain;
    if (approx != NULL) *approx = 1;
    return 1;
  }
  return 0;
}

/* TRUE while the text dump (lv_dump.c) decodes the whole log. The decoder
 * runs as it does for a fast-forward, with four things held back: the
 * snapshot store, the corrupt-log stop, the end-of-log callback to the host,
 * and the marquee queue. */
static bool s_eventScan = FALSE;

/* What the load's play stage learns of the whole log on its way through, for
 * the name Save Log File offers: every player the log has had with the team
 * each was on, and the map the lobby chose after the header was written.
 * Filled only while s_scanGathers is set, which is the play stage of a
 * loaded file and not the text dump. */
static bool       s_scanGathers = FALSE;
static LvRoster   s_roster;
static LvLobbyMap s_lobbyMap;

/* The players in the slots now, with their teams: those a snapshot brought,
 * for whom the log has no join. */
static void lv_rosterTakePlayers(void) {
  BYTE slot, team;
  char name[PLAYER_NAME_LEN];
  for (slot = 0; slot < MAX_TANKS; slot++) {
    if (!lv_playersIsInUse(slot)) {
      continue;
    }
    lv_playersGetPlayerName(slot, name, sizeof(name));
    if (s_roster.slotRow[slot] < 0) {
      lvRosterJoin(&s_roster, slot, name);
      lvRosterBot(&s_roster, slot, lv_playersIsBot(slot) != FALSE);
    }
    if (lv_screenGetSlotTeam(slot, &team)) {
      lvRosterTeam(&s_roster, slot, team);
    }
  }
}

/* The text dump's listener (lv_dump.c), NULL in every ordinary run. While it
 * is set the decoder runs as a fast-forward does, so nothing reaches the
 * host: the listener is given each record before it is applied and each
 * event line in place of the events panel. */
static const LvDecodeObserver *s_observer = NULL;

/* How playback of the open log ended (LV_PLAY_END_*, backend.h), and how
 * many snapshots playback has read. Both start again at each load. */
static int      s_playEnd       = LV_PLAY_END_NONE;
static uint32_t s_snapshotsRead = 0;
/* Whether the load's walk read the log through to its LOG_QUIT. */
static bool     s_logEndsWithQuit = FALSE;

int lv_screenPlayEnd(void) { return s_playEnd; }

bool lv_screenLogEndsWithQuit(void) { return s_logEndsWithQuit; }

uint32_t lv_screenSnapshotsRead(void) { return s_snapshotsRead; }

void lv_screenSetObserver(const LvDecodeObserver *observer) {
  s_observer  = observer;
  s_eventScan = (observer != NULL) ? TRUE : FALSE;
}

/* Hand the listener one record. A framed record's bytes are read and the
 * cursor put back, so the case below reads them again. An older file has no
 * frame, so its bytes cannot be taken without decoding them: len is -1. */
static void lv_observeRecord(BYTE code, bool framed, unsigned short evLen) {
  BYTE   bytes[LV_OBSERVE_PAYLOAD_MAX];
  size_t at;
  int    got = 0;

  if (s_observer == NULL || s_observer->record == NULL) {
    return;
  }
  if (framed == FALSE) {
    s_observer->record(s_observer->ctx, code, NULL, -1, -1);
    return;
  }
  at = lv_logGetCurrentPosition();
  if (evLen > 0) {
    int want = evLen < LV_OBSERVE_PAYLOAD_MAX ? evLen : LV_OBSERVE_PAYLOAD_MAX;
    got = logReadBytes(bytes, want);
    if (got < 0) {
      got = 0;
    }
  }
  lv_logSetPosition(at);
  s_observer->record(s_observer->ctx, code, bytes, got, (int)evLen);
}

void lv_screenProcessLog(unsigned short numEvents) {
  unsigned short count = 0;
  BYTE code;
  BYTE opt1, opt2, opt3, opt4, opt5, px, py, frame, onBoat;
  BYTE killX = 0, killY = 0; /* where a killed tank stood */
  char mem[4096 + 1024]; /* Extra space for snprintf format overhead with names */
  char str[4096];
  char name[256];
  char name2[256];

  while (count < numEvents) {
    /* Framing, not a single version: v2 brought it in and every version
       since keeps it. */
    bool isV2 = (g_lv->loadedLogVersion >= LOG_VERSION_V2);
    unsigned short evLen = 0; /* framed payload length after code */
    size_t payloadStart = 0;  /* where the framed payload begins */

    /* The count is off the recording and can name more events than the log
       holds. Once a read comes back short there are none left, so stop
       rather than count down the rest with nothing to read. */
    if (logReadBytes(&code, 1) != 1) {
      break;
    }

    if (isV2) {
      /* v2 frames every event as [type][u16 BE payload-length][payload].
         The cases below read their own fields; the cursor is then put at
         the end of the frame, however many bytes a case took. */
      BYTE lenBytes[2];
      if (logReadBytes(lenBytes, 2) != 2) {
        break;
      }
      evLen = (unsigned short)((lenBytes[0] << 8) | lenBytes[1]);
      payloadStart = lv_logGetCurrentPosition();
    }
    if (s_observer != NULL) {
      lv_observeRecord(code, isV2, evLen);
    }

    switch (code) {
    case log_PlayerJoined:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes(&opt4, 1);
      logReadBytes(&opt5, 1);
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)mem+1, (unsigned char)mem[0]);
      lv_utilPtoCString(mem, name);
      {
        BYTE accountFlags = 0;
        if (g_lv->loadedLogVersion == LOG_VERSION_V0) {
          /* Version 0: opt2-opt5 are IP address octets */
          snprintf(mem, sizeof(mem), "%d.%d.%d.%d", opt2, opt3, opt4, opt5);
          lv_dnsLookup(mem, str, sizeof(str));
          snprintf(mem, sizeof(mem), "%s", str);
        } else if (g_lv->loadedLogVersion >= LOG_VERSION_V1) {
          /* Version 1 and later: opt2-opt3 are 2-char country code,
           * opt4 is accountFlags (bit 0=WBN, bit 1=Steam, bit 5=bot),
           * opt5 reserved (zero in current writers). */
          snprintf(mem, sizeof(mem), "[%c%c]", opt2, opt3);
          accountFlags = opt4;
        }
        lv_playersSetPlayer(opt1, name, mem, 0, 0, 0, 0, 0, FALSE, 0, NULL, TRUE, FALSE, accountFlags);
      }
      lv_lagJoinRead(g_lv->timeRunning, opt1);
      if (!s_turnWalked) {
        lv_turnReadGone(g_lv->timeRunning, opt1);
      }
      if (s_scanGathers) {
        /* The join record's own flag, the one the panels' chip is from. */
        lvRosterJoin(&s_roster, opt1, name);
        lvRosterBot(&s_roster, opt1, lv_playersIsBot(opt1) != FALSE);
      }
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, name);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_PLAYER_JOINED, &args);
      }
      if (opt1 < MAX_TANKS) {
        g_lv->gameViewHud[opt1].alive = true;
        g_lv->gameViewHud[opt1].respawnTimeMs = g_lv->timeRunning;
      }
      break;
    case log_PlayerQuit:
      logReadBytes(&opt1, 1);
      if (!s_turnWalked) {
        lv_turnReadGone(g_lv->timeRunning, opt1);
      }
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      lv_playersLeaveGame(opt1, TRUE);
      if (s_eventScan || s_scanGathers) {
        lv_builderTripsPlayerLeft(opt1);
      }
      if (s_scanGathers) {
        lvRosterQuit(&s_roster, opt1);
      }
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_QUIT_GAME, &args);
      }
      if (opt1 < MAX_TANKS) {
        g_lv->gameViewHud[opt1].alive = false;
        if (g_lv->gameView && opt1 == g_lv->cameraSlot) {
          /* Advance camera to next in-use slot. Mirrors Tab cycle in
           * logviewer.c:651-660. The `next != opt1` guard skips the
           * leaving player explicitly: lv_playersIsInUse(opt1) may still
           * return TRUE here, and we don't want the camera to bounce
           * back. */
          BYTE start = g_lv->cameraSlot;
          BYTE found = start;
          BYTE i;
          for (i = 1; i <= MAX_TANKS; i++) {
            BYTE next = (BYTE)((start + i) % MAX_TANKS);
            if (next != opt1 && lv_playersIsInUse(next)) {
              found = next;
              break;
            }
          }
          g_lv->cameraSlot = found;
          g_lv->wantScreenUpdate = TRUE;
        }
      }
      break;
    case log_LostMan:
      logReadBytes(&opt1, 1);
      {
        /* Where the man stood, so a click on the events panel line can
           show the place. The server writes this record in the middle of
           the tick, before the tick's log_LgmLocation, and the tick began
           with every builder's place wiped (lv_playersLgmZero): his place
           now is (0,0). The last place he was named on, in the tick before,
           is where he died. The record itself names no place. */
        BYTE lgmX = 0, lgmY = 0;
        MessageArgs args = {0};
        lv_playersGetLgmLastPlace(opt1, &lgmX, &lgmY);
        lv_playersSetLgmDead(opt1);
        lv_playersGetPlayerName(opt1, str, sizeof(str));
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        /* The log does not say who shot the man: the line is about the
           player that lost him. */
        lv_messageTagPlayers(opt1, -1);
        lv_messageAddAt(LV_EVK_BUILDER_LOST, lgmX, lgmY, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_LGM_DEAD, &args);
      }
      break;
    case log_MapChange:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      lv_screenMapChange(opt1, opt2, opt3);
      break;
    case log_ChangeName:
      logReadBytes(&opt1, 1);
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)mem+1, (unsigned char)mem[0]);
      lv_utilPtoCString(mem, str);
      lv_playersSetPlayerName(opt1, str);
      if (s_scanGathers) {
        lvRosterRename(&s_roster, opt1, str);
      }
      break;
    case log_AllyRequest:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      lv_playersGetPlayerName(opt2, mem, sizeof(mem));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        snprintf(args.otherName, sizeof(args.otherName), "%.*s", (int)sizeof(args.otherName) - 1, mem);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_ALLY_REQUEST, &args);
      }
      break;
    case log_AllyAccept:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      lv_playersAcceptAlliance(opt1, opt2);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      lv_playersGetPlayerName(opt2, mem, sizeof(mem));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        snprintf(args.otherName, sizeof(args.otherName), "%.*s", (int)sizeof(args.otherName) - 1, mem);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_ALLY_ACCEPT, &args);
      }
      break;
    case log_AllyLeave:
      logReadBytes(&opt1, 1);
      lv_playersLeaveAlliance(opt1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_ALLY_LEAVE, &args);
      }
      break;
    case log_SoundBuild:
    case log_SoundFarm:
    case log_SoundShoot:
    case log_SoundHitTank:
    case log_SoundHitTree:
    case log_SoundHitWall:
    case log_SoundMineLay:
    case log_SoundMineExplode:
    case log_SoundExplosion:
    case log_SoundBigExplosion:
    case log_SoundManDie:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);

      if (code == log_SoundBuild) {
        opt3 = manBuildingNear;
      } else if (code == log_SoundFarm) {
        opt3 = farmingTreeNear;
      } else if (code == log_SoundShoot) {
        opt3 = shootSelf;
      } else if (code == log_SoundHitTank) {
        opt3 = hitTankNear;
      } else if (code == log_SoundHitWall) {
        opt3 = shotBuildingNear;
      } else if (code == log_SoundMineLay) {
        opt3 = manLayingMineNear;
      } else if (code ==log_SoundMineExplode) {
        opt3 = mineExplosionNear;
      } else if (code == log_SoundExplosion) {
        opt3 = mineExplosionNear;
      } else if (code == log_SoundBigExplosion) {
        opt3 = bigExplosionNear;
      } else if (code == log_SoundHitTree) {
        opt3 = shotTreeNear;
      } else {
         opt3 = manDyingNear;
      }
      lv_soundDist(opt3, opt1, opt2);
      break;
    case log_PlayerLocation:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes(&opt4, 1);
      logReadBytes(&opt5, 1);
      lv_utilGetNibbles(opt4, &px, &py);
      lv_utilGetNibbles(opt5, &frame, &onBoat);
      if (!s_turnWalked) {
        /* A feed has no walk: its tracks are filled as it plays. */
        lv_turnReadLocation(g_lv->timeRunning, opt1, opt2, opt3, frame);
      }
      if (opt2 != 0) {
        lv_playersUpdateTank(opt1, opt2, opt3, px, py, frame, onBoat);
        if (opt1 < MAX_TANKS && !g_lv->gameViewHud[opt1].alive) {
          g_lv->gameViewHud[opt1].alive = true;
          g_lv->gameViewHud[opt1].respawnTimeMs = g_lv->timeRunning;
        }
      }
      break;
    case log_TankSetStock:
      logReadBytes(&opt1, 1);  /* player */
      logReadBytes(&opt2, 1);  /* shells */
      logReadBytes(&opt3, 1);  /* mines */
      logReadBytes(&opt4, 1);  /* armour */
      logReadBytes(&opt5, 1);  /* trees */
      lv_screenSetTankStock(opt1, opt2, opt3, opt4, opt5);
      break;
    case log_TankSetModifiers: {
      /* player, then a length-prefixed blob of the six modifier bytes, or
         eight when the speed is past a byte: the six, then the whole speed
         as a big-endian u16. */
      BYTE modLen;
      BYTE mods[6];
      logReadBytes(&opt1, 1);
      logReadBytes(&modLen, 1);
      /* Consume the blob whatever its length byte says, so a record with the
         wrong length costs this one value and not the reader's alignment for
         the rest of the file. Only a six- or eight-byte blob is a modifier
         set. */
      if (modLen > 0) {
        logReadBytes((BYTE *)mem, modLen);
      }
      if (modLen == sizeof(mods) || modLen == sizeof(mods) + 2) {
        uint16_t speed;
        memcpy(mods, mem, sizeof(mods));
        speed = mods[0];
        if (modLen == sizeof(mods) + 2) {
          speed = (uint16_t)((((BYTE *)mem)[6] << 8) | ((BYTE *)mem)[7]);
        }
        lv_screenSetTankModifiers(opt1, mods, speed);
      }
      break;
    }
    case log_Shell:
      s_tickSawShell = TRUE;
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes(&opt4, 1);
      lv_utilGetNibbles(opt3, &px, &py);
      lv_shellsAddItem(&g_lv->shs, opt1, opt2, px, py, opt4);
      break;
    case log_LgmLocation:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes(&opt4, 1);
      lv_utilGetNibbles(opt1, &onBoat, &frame);
      lv_utilGetNibbles(opt4, &px, &py);
      lv_playersUpdateLgm(onBoat, opt2, opt3, px, py, frame);
      lv_playersLgmNoteTime(onBoat, g_lv->timeRunning);
      break;
    case log_MessageAll:
      logReadBytes(&opt1, 1);
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      lv_utilPtoCString(mem, str);
      lv_playersGetPlayerName(opt1, name, sizeof(name));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, name);
        snprintf(args.string1, sizeof(args.string1), "%.*s", (int)sizeof(args.string1) - 1, str);
        lv_messageTagPlayers(opt1, -1);
        lv_messageTagChat(name, NULL, str);
        lv_messageAdd(LV_EVK_CHAT, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_MSG_ALL, &args);
      }
      break;
    case log_MessagePlayers:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      lv_utilPtoCString(mem, str);
      lv_playersGetPlayerName(opt1, name, sizeof(name));
      lv_playersGetPlayerName(opt2, name2, sizeof(name2));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, name);
        snprintf(args.otherName, sizeof(args.otherName), "%.*s", (int)sizeof(args.otherName) - 1, name2);
        snprintf(args.string1, sizeof(args.string1), "%.*s", (int)sizeof(args.string1) - 1, str);
        lv_messageTagPlayers(opt1, -1);
        {
          /* The Chat panel's note on who the line went to: the sender's
             team (a team address) or one player. */
          char note[FILENAME_MAX];
          const char *rendered;
          if (CHAT_DEST_IS_TEAM(opt2)) {
            rendered = langGetText(STR_LV_CHAT_TEAM);
          } else {
            MessageArgs toArgs = {0};
            snprintf(toArgs.playerName, sizeof(toArgs.playerName), "%.*s",
                     (int)sizeof(toArgs.playerName) - 1, name2);
            rendered = langGetTextFmt(STR_LV_CHAT_TO, &toArgs);
          }
          snprintf(note, sizeof(note), "%s", rendered ? rendered : "");
          lv_messageTagChat(name, note, str);
        }
        lv_messageAdd(LV_EVK_CHAT, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_MSG_PLAYERS, &args);
      }
      break;
    case log_MessageServer:
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      lv_utilPtoCString(mem, str);
      if (s_scanGathers) {
        /* The server's line about a map the host chose in the lobby. */
        lvLobbyMapNamed(&s_lobbyMap, lvMapChangeName(str));
      }
      {
        MessageArgs args = {0};
        snprintf(args.string1, sizeof(args.string1), "%.*s", (int)sizeof(args.string1) - 1, str);
        lv_messageAdd(LV_EVK_GAME, networkMessage, MESSAGE_NETSERVER, STR_LV_MSG_SERVER, &args);
      }
      break;
    case log_ServerText:
      /* A server line with the destination it was published to: opt1 the team
         it was held to, opt2 the slot. A line the whole game saw carries 0 and
         0xFF and reads like any other server line; one that reached a single
         team or a single player says so, because the recording is the only
         place that difference is visible. */
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      lv_utilPtoCString(mem, str);
      {
        MessageArgs args = {0};
        /* The destination and the line share one 64-byte argument, so each
           part carries its own precision — the same defence the message cases
           above use against a name or a line longer than the field. */
        if (opt2 != 0xFF) {
          lv_playersGetPlayerName(opt2, name, sizeof(name));
          snprintf(args.string1, sizeof(args.string1), "[to %.*s] %.*s",
                   16, name, 36, str);
        } else if (opt1 != 0) {
          snprintf(args.string1, sizeof(args.string1), "[to team %u] %.*s",
                   (unsigned)opt1, 36, str);
        } else {
          snprintf(args.string1, sizeof(args.string1), "%.*s",
                   (int)sizeof(args.string1) - 1, str);
        }
        lv_messageAdd(LV_EVK_GAME, networkMessage, MESSAGE_NETSERVER, STR_LV_MSG_SERVER, &args);
      }
      break;
    case log_VoiceEveryone:
      /* A scenario changed who hears a player's voice. The players were each
         told in their own language, so the viewer says it the same way, with
         the same two lines the game prints. */
      logReadBytes(&opt1, 1);
      {
        MessageArgs args = {0};
        lv_messageAdd(LV_EVK_GAME, networkMessage, MESSAGE_NETSERVER,
                      opt1 ? STR_VOICE_EVERYONE_ON : STR_VOICE_EVERYONE_OFF,
                      &args);
      }
      break;
    case log_GameTimeSet:
      /* The round's game time, as a big-endian int32 of 20 ms frames. The
         viewer counts gmeLength down a frame at a time, one per log entry,
         the way the server does, so adopting the recorded value keeps a
         replay's clock on the round's own remaining time instead of the
         length the round opened with. */
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes(&opt4, 1);
      g_lv->gmeLength = (int32_t)(((uint32_t)opt1 << 24) |
                                  ((uint32_t)opt2 << 16) |
                                  ((uint32_t)opt3 << 8)  |
                                  (uint32_t)opt4);
      break;
    case log_RuleSet:
      /* One simulation rule a scenario changed: the rule's index as a
         big-endian u16, then the value the field ended up holding as a
         pascal blob of eight bytes. A loaded file's changes were all
         collected by the load walk, so the append finds this one there and
         adds nothing; a live feed has no walk, and this is how its changes
         arrive. Either way the rules are then read again at the playhead.
         A record that does not decode, or runs out of bytes before its
         blob does, is consumed and changes nothing. */
      {
        int    ruleIndex;
        double ruleValue;
        bool   whole;
        whole = logReadBytes(&opt1, 1) == 1 && logReadBytes(&opt2, 1) == 1 &&
                logReadBytes((BYTE *)mem, 1) == 1;
        whole = whole &&
                logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]) ==
                    (int)(unsigned char)mem[0];
        if (whole &&
            lv_ruleSetDecode(opt1, opt2, (BYTE)mem[0], (const BYTE *)(mem+1),
                             &ruleIndex, &ruleValue)) {
          lv_ruleChangeAppend(g_lv->timeRunning, ruleIndex, ruleValue, TRUE);
          lv_rulesRefresh();
        }
      }
      break;
    case log_ScnPanel:
    case log_ScnScore:
    case log_ScnAnnounce:
    case log_ScnMarker:
    case log_ScnStatus:
      /* A scenario panel's display list, a score row, the announcement
         line, a map marker or a status line, stored for the playhead. On a
         loaded file this leaves the stores as a rebuild at this time would;
         on a live feed,
         which has no walk, it is the only way they fill, and the record is
         indexed here so a seek back can rebuild from it. The reader
         consumes the record's own lengths, so everything after it is still
         read from the right byte. An announcement that was stored is also
         posted to the newswire, here and not in the store step, so a rebuild
         never posts it again. */
      {
        int presKey = lv_presReadRecord(code, isV2 ? evLen : 0u,
                                        g_lv->timeRunning);
        if (presKey >= 0 && isV2) {
          lv_presLiveIndex(g_lv->timeRunning, code, presKey, payloadStart,
                           evLen);
        }
        if (presKey >= 0 && code == log_ScnAnnounce) {
          lv_presPostAnnounce(&s_presPayload);
        }
      }
      break;
    case log_ScnHint:
      /* An order a scenario gave one bot: the bot's slot, then the verb the
         order led with as a pascal string. Read and dropped — the viewer
         shows nothing for it — and what this case has to do is consume the
         record's bytes so everything after it is still read from the right
         byte. */
      logReadBytes(&opt1, 1);
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      break;
    case log_ServerTick:
      s_tickSawServerTick = TRUE;
      /* The server's game tick at this entry, as a big-endian u32. A loaded
         file's anchors were all collected by the load walk; a live feed has
         no walk, and this is how its anchors arrive. The record is consumed
         by its framed length whatever that says, and read as a tick only
         when the length is four. */
      if (isV2) {
        size_t payloadPos = lv_logGetCurrentPosition();
        BYTE   t[4];
        if (evLen == 4 && logReadBytes(t, 4) == 4 && !s_wtWalked) {
          lv_tickAnchorAdd(g_lv->timeRunning,
                           ((uint32_t)t[0] << 24) | ((uint32_t)t[1] << 16) |
                           ((uint32_t)t[2] << 8)  | (uint32_t)t[3],
                           FALSE);
        }
        lv_logSetPosition(payloadPos + evLen);
      } else {
        /* Never written to an unframed file. Four bytes, as the byte walker
           sizes it. */
        BYTE t[4];
        logReadBytes(t, 4);
      }
      break;
    case log_PlayerLag:
      /* One player's lag: the player, the RTT and the rewind. Read when the
         record holds the four bytes; the bytes after them are a later
         version's, and the frame's length below skips them. */
      if (isV2) {
        BYTE b[4];
        if (evLen >= 4 && logReadBytes(b, 4) == 4) {
          lv_lagRecordRead(g_lv->timeRunning, b);
        }
      } else {
        /* Never written to an unframed file. Four bytes, as the byte walker
           sizes it. */
        BYTE b[4];
        logReadBytes(b, 4);
      }
      break;
    case log_OverrunStats:
      /* The server's timing and the bots' overruns. Only a framed file has
         them, and the frame's length below ends the record wherever the
         read stopped. */
      if (isV2) {
        lv_overrunReadPayload(g_lv->timeRunning, evLen);
      }
      break;
    case log_BotHostData:
      /* The server's bot placement for one host. Only a framed file has
         them, and the frame's length below ends the record wherever the
         read stopped. */
      if (isV2) {
        lv_botHostReadPayload(g_lv->timeRunning, evLen);
      }
      break;
    case log_BuilderCheck:
      /* What the server tested when a shell's blast came near a builder,
         for the Server Check of the hit boxes. Only a framed file has
         them; the frame's length ends the record. The text dump and the
         load's scans keep none. */
      if (isV2 && !s_eventScan && !s_scanGathers) {
        lv_scReadRecord(g_lv->timeRunning, evLen);
      }
      break;
    case log_SlowTick:
      /* One slow server frame: into the track, and a line of the events
         panel. Only a framed file has them, and the frame's length below
         ends the record wherever the read stopped. */
      if (isV2) {
        SlowTickRecord rec;
        bool ok;
        if (lv_slowTickReadPayload(evLen, &rec, &ok) && ok) {
          lv_slowTickTrackAdd(&s_slowTickTrack, g_lv->timeRunning, &rec);
          lv_slowTickPostLine(&rec);
        }
      }
      break;
    case log_PlayerAccount:
      /* A player's account flags: the slot and the flags. wbvsummary takes
         them from the record itself (lv_observeRecord). Nothing here shows
         them, so the record posts no line, and the frame's length below
         skips it. */
      if (!isV2) {
        /* Never written to an unframed file. Two bytes, as the byte walker
           sizes it. */
        BYTE b[2];
        logReadBytes(b, 2);
      }
      break;
    case log_Pause:
    case log_Resume:
      /* A pause of the AI players or of the whole game began or ended: a
         line of the events panel, of the game kind (lv_pause_line.h). Only a
         framed file has them. A payload too short to be one is consumed and
         ignored, and the frame's length below ends the record wherever the
         read stopped. */
      if (isV2) {
        BYTE b[RESUME_RECORD_BYTES];
        int want = (code == log_Pause) ? PAUSE_RECORD_BYTES : RESUME_RECORD_BYTES;
        PauseRecord rec;
        if (evLen >= want && logReadBytes(b, want) == want &&
            (code == log_Pause ? pauseRecordDecodePause(b, want, &rec)
                               : pauseRecordDecodeResume(b, want, &rec))) {
          MessageArgs args;
          langid lineId;
          name[0] = '\0';
          if (lvPauseWhoIsSlot(rec.who)) {
            lv_playersGetPlayerName(rec.who, name, sizeof(name));
          }
          lineId = lvPauseLineChoose(&rec, code == log_Resume, name, &args);
          lv_messageAdd(LV_EVK_GAME, networkMessage, MESSAGE_NETSERVER, lineId,
                        &args);
        }
      }
      break;
    case log_BaseSetOwner:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      lv_basesSetOwner(&g_lv->bs, opt1, opt2, opt3);
      break;
    case log_BaseSetStock:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes(&opt4, 1);
      lv_basesSetStock(&g_lv->bs, opt1, opt2, opt3, opt4);
      /* opt1 is the 0-based base index in the log (the server emits it
       * post-decrement — see basesSetBase / basesUpdateStock in
       * src/bolo/bases.c). */
      break;
    case log_PillSetOwner:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      lv_pillsSetPillOwner(&g_lv->pb, opt1, opt2, opt3);
      break;
    case log_PillSetPlace:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      lv_pillsSetPos(&g_lv->pb, opt1, opt2, opt3);
      break;
    case log_PillSetHealth:
      /* v3 names the pillbox and its armour in a byte each. Up to v2 the
         pair shared one byte — index in the high nibble, armour in the low
         — which is all the armour a pillbox could hold back then. Reading
         two bytes from an older file would take the next record's type
         code as the armour and lose the stream from there, so the length
         follows the version the file states. */
      logReadBytes(&opt1, 1);
      if (g_lv->loadedLogVersion >= LOG_VERSION_V3) {
        logReadBytes(&opt2, 1);
        lv_screenPillSetHealth(opt1, opt2);
      } else {
        lv_utilGetNibbles(opt1, &opt2, &opt3);
        lv_screenPillSetHealth(opt2, opt3);
      }
      break;
    case log_PillSetInTank:
      logReadBytes(&opt1, 1);
      lv_utilGetNibbles(opt1, &opt2, &opt3);
      lv_pillsSetInTank(&g_lv->pb, opt2, opt3);
      break;
    case log_EntityChange:
      /* One pillbox, base or start has joined the map or left it. opt1 is
         which list, opt2 the item's number counting from zero — the three
         modules count from one — and opt3 whether it is now on the map. The
         pascal blob after them is the item's map record, six bytes for a
         pillbox or a base and three for a start, the same bytes a live client
         gets on the wire. A removal keeps the slot and the count, so every
         number above it goes on meaning the same item. */
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      {
        BYTE num = (BYTE)(opt2 + 1);
        const BYTE *rec = (const BYTE *)(mem + 1);
        BYTE recLen = (BYTE)mem[0];
        switch (opt1) {
        case LV_ENTITY_KIND_PILL:
          if (opt3 != 0) {
            if (recLen >= 6) {
              pillbox item;
              memset(&item, 0, sizeof(item));
              item.x = rec[0];
              item.y = rec[1];
              item.owner = rec[2];
              item.armour = rec[3];
              item.speed = rec[4];
              item.inTank = rec[5] ? TRUE : FALSE;
              lv_pillsInstallItem(&g_lv->pb, &item, num);
            }
          } else {
            lv_pillsRemoveItem(&g_lv->pb, num);
          }
          break;
        case LV_ENTITY_KIND_BASE:
          if (opt3 != 0) {
            if (recLen >= 6) {
              base item;
              memset(&item, 0, sizeof(item));
              item.x = rec[0];
              item.y = rec[1];
              item.owner = rec[2];
              item.armour = rec[3];
              item.shells = rec[4];
              item.mines = rec[5];
              lv_basesInstallItem(&g_lv->bs, &item, num);
            }
          } else {
            lv_basesRemoveItem(&g_lv->bs, num);
          }
          break;
        case LV_ENTITY_KIND_START:
          if (opt3 != 0) {
            if (recLen >= 3) {
              start item;
              memset(&item, 0, sizeof(item));
              item.x = rec[0];
              item.y = rec[1];
              item.dir = rec[2];
              lv_startsInstallItem(&g_lv->ss, &item, num);
            }
          } else {
            lv_startsRemoveItem(&g_lv->ss, num);
          }
          break;
        default:
          /* A kind with no list behind it. The framed length has already
             been consumed, so there is nothing to resynchronise. */
          break;
        }
      }
      g_lv->wantScreenUpdate = TRUE;
      break;
    case log_EntityMasks:
      s_tickSawEntityMasks = TRUE;
      /* Which indices are on the map, as three big-endian 16-bit masks — the
         part the snapshot before this one had nowhere to put. Bit i stands
         for index i counting from zero; a bit at or above a list's own count
         names no item and is skipped. Only the flags move: the counts and the
         records are the ones the snapshot installed, and taking an item off
         the map keeps its record, so an index put back holds the item it
         always held. That makes a snapshot and this record together enough to
         state the world, which is what a seek lands on. */
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      logReadBytes(&opt3, 1);
      logReadBytes(&opt4, 1);
      logReadBytes(&opt5, 1);
      logReadBytes(&px, 1);
      {
        unsigned short pillMask  = (unsigned short)((opt1 << 8) | opt2);
        unsigned short baseMask  = (unsigned short)((opt3 << 8) | opt4);
        unsigned short startMask = (unsigned short)((opt5 << 8) | px);
        BYTE num;
        BYTE total;

        /* Each count is clamped to its list's size before it is walked: a
           16-bit mask cannot name anything past index 15 anyway, and a count
           a malformed blob left above the array is not a number this loop
           should reach for. */
        total = lv_pillsGetNumPills(&g_lv->pb);
        if (total > MAX_PILLS) total = MAX_PILLS;
        for (num = 1; num <= total; num++) {
          lv_pillsSetActive(&g_lv->pb, num,
                            (pillMask & (1u << (num - 1))) != 0);
        }
        total = lv_basesGetNumBases(&g_lv->bs);
        if (total > MAX_BASES) total = MAX_BASES;
        for (num = 1; num <= total; num++) {
          lv_basesSetActive(&g_lv->bs, num,
                            (baseMask & (1u << (num - 1))) != 0);
        }
        total = lv_startsGetNumStarts(&g_lv->ss);
        if (total > MAX_STARTS) total = MAX_STARTS;
        for (num = 1; num <= total; num++) {
          lv_startsSetActive(&g_lv->ss, num,
                             (startMask & (1u << (num - 1))) != 0);
        }
      }
      g_lv->wantScreenUpdate = TRUE;
      break;
    case log_KillPlayer:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      lv_playersGetPlayerName(opt1, mem, sizeof(mem));
      /* Where the tank died, read before the death below takes it off the
         map, so a click on the events panel line can show the place. */
      {
        BYTE tkPx = 0, tkPy = 0, tkFrame = 0;
        bool tkBoat = FALSE;
        lv_playersGetTankDetails(opt1, &killX, &killY, &tkPx, &tkPy, &tkFrame, &tkBoat);
      }
      if (opt1 == opt2 || opt2 == NEUTRAL) {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, mem);
        lv_messageTagPlayers(opt1, -1);
        lv_messageAddAt(LV_EVK_TANK_KILLED, killX, killY, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_PLAYER_DIED, &args);
      } else {
        MessageArgs args = {0};
        lv_playersGetPlayerName(opt2, str, sizeof(str));
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        snprintf(args.otherName, sizeof(args.otherName), "%.*s", (int)sizeof(args.otherName) - 1, mem);
        lv_messageTagPlayers(opt2, opt1);
        lv_messageAddAt(LV_EVK_TANK_KILLED, killX, killY, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_PLAYER_KILLED, &args);
      }
      if (opt1 < MAX_TANKS) g_lv->deaths[opt1]++;
      if (opt2 != opt1 && opt2 != NEUTRAL && opt2 < MAX_TANKS) {
        g_lv->kills[opt2]++;
      }
      lv_playersUpdateTank(opt1, 0, 0, 0, 0, 0, TRUE);
      if (opt1 < MAX_TANKS) {
        g_lv->gameViewHud[opt1].alive = false;
        g_lv->gameViewHud[opt1].deathTimeMs = g_lv->timeRunning;
      }
      break;
    case log_PlayerRejoin:
      logReadBytes(&opt1, 1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_PLAYER_REJOINED, &args);
      }
      if (opt1 < MAX_TANKS) {
        g_lv->gameViewHud[opt1].alive = true;
        g_lv->gameViewHud[opt1].respawnTimeMs = g_lv->timeRunning;
      }
      break;
    case log_PlayerLeaving:
      logReadBytes(&opt1, 1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_PLAYER_LEAVING, &args);
      }
      if (opt1 < MAX_TANKS) {
        g_lv->gameViewHud[opt1].alive = false;
        if (g_lv->gameView && opt1 == g_lv->cameraSlot) {
          /* Advance camera to next in-use slot. Mirrors Tab cycle in
           * logviewer.c:651-660. The `next != opt1` guard skips the
           * leaving player explicitly: lv_playersIsInUse(opt1) may still
           * return TRUE here, and we don't want the camera to bounce
           * back. */
          BYTE start = g_lv->cameraSlot;
          BYTE found = start;
          BYTE i;
          for (i = 1; i <= MAX_TANKS; i++) {
            BYTE next = (BYTE)((start + i) % MAX_TANKS);
            if (next != opt1 && lv_playersIsInUse(next)) {
              found = next;
              break;
            }
          }
          g_lv->cameraSlot = found;
          g_lv->wantScreenUpdate = TRUE;
        }
      }
      break;
    case log_PlayerDied:
      logReadBytes(&opt1, 1);
      lv_playersUpdateTank(opt1, 0, 0, 0, 0, 0, TRUE);
      if (opt1 < MAX_TANKS) {
        g_lv->gameViewHud[opt1].alive = false;
        g_lv->gameViewHud[opt1].deathTimeMs = g_lv->timeRunning;
      }
      break;
    case log_SaveMap:
      /* No-op — marker event with no visual effect on replay */
      break;
    case log_LobbyEnter:
      if (s_scanGathers) {
        lvLobbyMapEnter(&s_lobbyMap);
      }
      lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_LOBBY_OPENED, NULL);
      break;
    case log_LobbyExit:
      if (s_scanGathers) {
        lvLobbyMapExit(&s_lobbyMap);
      }
      lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_GAME_STARTED, NULL);
      break;
    case log_PlayerReady:
      logReadBytes(&opt1, 1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_PLAYER_READY, &args);
      }
      break;
    case log_PlayerUnready:
      logReadBytes(&opt1, 1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_PLAYER_UNREADY, &args);
      }
      break;
    case log_TeamSet:
      logReadBytes(&opt1, 1);
      logReadBytes(&opt2, 1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        if (opt2 == 0) {
          lv_messageAdd(LV_EVK_PLAYER, networkStatus, MESSAGE_NETSERVER, STR_LV_PLAYER_LEFT_TEAM, &args);
        } else {
          args.number = opt2;
          lv_messageAdd(LV_EVK_PLAYER, networkStatus, MESSAGE_NETSERVER, STR_LV_PLAYER_JOINED_TEAM, &args);
        }
      }
      /* The slot's team, for the team panels. The line above is playback's
         alone; a rebuild sets the team without it. A feed indexes it here,
         since it has no walk to. */
      {
        int teamKey = lv_presStoreTeam(opt1, opt2, g_lv->timeRunning);
        if (s_scanGathers) {
          lvRosterTeam(&s_roster, opt1, opt2);
        }
        if (isV2) {
          lv_presLiveIndex(g_lv->timeRunning, code, teamKey, payloadStart,
                           evLen);
        }
      }
      break;
    case log_CountdownStart:
      lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_COUNTDOWN_START, NULL);
      break;
    case log_CountdownCancel:
      lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_COUNTDOWN_CANCEL, NULL);
      break;
    case log_MapSkipVote:
      logReadBytes(&opt1, 1);
      lv_playersGetPlayerName(opt1, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_GAME, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_MAP_SKIP_VOTE, &args);
      }
      break;
    case log_MapSkipApplied:
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      lv_utilPtoCString(mem, str);
      if (s_scanGathers) {
        /* The map a skip vote went to. */
        lvLobbyMapNamed(&s_lobbyMap, str);
      }
      {
        MessageArgs args = {0};
        snprintf(args.string1, sizeof(args.string1), "%.*s", (int)sizeof(args.string1) - 1, str);
        lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_MAP_SKIPPED, &args);
      }
      break;
    case log_GameSettings:
      /* Panel data, not a chat line: the Game Information window reads the
         settings back out of the store, so nothing goes to the newswire. */
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      lv_screenPlaybackGameSettings((BYTE *)(mem+1), (unsigned char)mem[0]);
      break;
    case log_MapName:
      /* Panel data like the settings above. A loaded file's walk has already
         taken the name, before the game information was set up; a live feed
         has no walk, so there the name arrives here and is shown again. */
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      if (!s_gameSettingsWalked) {
        lv_screenStoreMapName((BYTE *)(mem+1), (unsigned char)mem[0]);
        lv_frontEndSetGameInformation(FALSE, g_lv->versionMajor, g_lv->versionMinor, g_lv->versionRevision, g_lv->mapName, g_lv->gt, g_lv->allowHiddenMines, g_lv->ai, g_lv->gmeStartDelay, g_lv->gmeLength, g_lv->wbnKey, g_lv->gmeCreateTime);
      }
      break;
    case log_BalanceApplied:
      lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_TEAM_BALANCE, NULL);
      break;
    case log_GameVoteStart:
      logReadBytes(&opt1, 1);  /* kind */
      logReadBytes(&opt2, 1);  /* initiator */
      logReadBytes(&opt3, 1);  /* team (0 = global) */
      lv_playersGetPlayerName(opt2, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_GAME, newsWireMessage, MESSAGE_NEWSWIRE,
                      opt1 == GAME_VOTE_KIND_SURRENDER
                          ? STR_LV_VOTE_START_SURRENDER
                          : STR_LV_VOTE_START_LOBBY,
                      &args);
      }
      break;
    case log_GameVoteCast:
      logReadBytes(&opt1, 1);  /* kind */
      logReadBytes(&opt2, 1);  /* player */
      logReadBytes(&opt3, 1);  /* voteYes (0/1) */
      lv_playersGetPlayerName(opt2, str, sizeof(str));
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, str);
        lv_messageAdd(LV_EVK_GAME, newsWireMessage, MESSAGE_NEWSWIRE,
                      opt3 ? STR_LV_VOTE_CAST_YES : STR_LV_VOTE_CAST_NO,
                      &args);
      }
      break;
    case log_GameVoteEnd:
      logReadBytes(&opt1, 1);  /* kind */
      logReadBytes(&opt2, 1);  /* result */
      lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER,
                    opt2 ? STR_LV_VOTE_PASSED : STR_LV_VOTE_FAILED, NULL);
      break;
    case log_Ping:
      /* sender + kind + worldX (BE u16) + worldY (BE u16). */
      logReadBytes(&opt1, 1);  /* sender */
      logReadBytes(&opt2, 1);  /* kind */
      logReadBytes(&opt3, 1);  /* worldX high */
      logReadBytes(&opt4, 1);  /* worldX low */
      logReadBytes(&opt5, 1);  /* worldY high */
      {
        BYTE yLo = 0;
        uint16_t wx, wy;
        logReadBytes(&yLo, 1);
        wx = (uint16_t)((opt3 << 8) | opt4);
        wy = (uint16_t)((opt5 << 8) | yLo);
        lv_pingAdd(opt1, opt2, wx, wy);
        lv_playersGetPlayerName(opt1, str, sizeof(str));
        {
          MessageArgs args = {0};
          snprintf(args.playerName, sizeof(args.playerName), "%.*s",
                   (int)sizeof(args.playerName) - 1, str);
          /* A ping names a place: its world coordinate is 256 to the cell. */
          lv_messageTagPlayers(opt1, -1);
          lv_messageTagPing(opt2);
          lv_messageAddAt(LV_EVK_CHAT, wx >> 8, wy >> 8, newsWireMessage,
                          MESSAGE_NEWSWIRE, pingKindMessageId(opt2), &args);
        }
      }
      break;
    case log_SpectatorJoined:
      logReadBytes(&opt1, 1);  /* spectator slot */
      logReadBytes(&opt2, 1);  /* country[0] */
      logReadBytes(&opt3, 1);  /* country[1] */
      logReadBytes(&opt4, 1);  /* wbnFlags (not displayed) */
      logReadBytes(&opt5, 1);  /* reserved */
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)mem+1, (unsigned char)mem[0]);
      lv_utilPtoCString(mem, name);
      {
        /* Prefix the 2-char country into {player} only when present and not
           the "XX" unknown sentinel; the [%c%c] tag is a raw country code and
           is not localized. */
        MessageArgs args = {0};
        if (opt2 != 0 && opt3 != 0 && !(opt2 == 'X' && opt3 == 'X')) {
          snprintf(args.playerName, sizeof(args.playerName), "[%c%c] %s", opt2, opt3, name);
        } else {
          snprintf(args.playerName, sizeof(args.playerName), "%s", name);
        }
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_SPEC_JOINED, &args);
      }
      break;
    case log_SpectatorLeft:
      logReadBytes(&opt1, 1);  /* spectator slot */
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)mem+1, (unsigned char)mem[0]);
      lv_utilPtoCString(mem, name);
      {
        MessageArgs args = {0};
        snprintf(args.playerName, sizeof(args.playerName), "%s", name);
        lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_SPEC_LEFT, &args);
      }
      break;
    case log_SpectatorChat:
      /* A spectator's lobby chat line (serverSimReceiveSpectatorChat). */
      logReadBytes(&opt1, 1);  /* sender spectator slot */
      logReadBytes((BYTE *)mem, 1);
      logReadBytes((BYTE *)(mem+1), (unsigned char)mem[0]);
      lv_utilPtoCString(mem, str);  /* copies the message out of mem */
      {
        MessageArgs args = {0};
        args.number = opt1;
        snprintf(args.string1, sizeof(args.string1), "%s", str);
        {
          /* The Chat panel names the spectator by number, as the Events
             panel's line does. */
          char from[FILENAME_MAX];
          const char *rendered = langGetTextFmt(STR_LV_CHAT_SPECTATOR, &args);
          snprintf(from, sizeof(from), "%s", rendered ? rendered : "");
          lv_messageTagChat(from, NULL, str);
        }
        lv_messageAdd(LV_EVK_CHAT, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_SPEC_CHAT, &args);
      }
      break;
    default:
      if (isV2) {
        /* Unknown future event type: skip its framed payload and keep
           going. evLen is a full u16 so it can exceed the v1 per-type
           maximum; advance the read cursor directly. */
        lv_logSetPosition(lv_logGetCurrentPosition() + evLen);
      } else if (s_eventScan || s_scanGathers) {
        /* The text dump and the load only read ahead. They end here and
           leave the report, and the closing of the log, to the playback
           that reaches this byte for real. */
        g_lv->isPlaying = FALSE;
        s_playEnd = LV_PLAY_END_BAD;
        count = numEvents;
      } else {
        s_playEnd = LV_PLAY_END_BAD;
        lv_windowStop(TRUE);
        count = numEvents;
      }
      break;

    }
    /* The frame's length decides where the next event starts, not the
       fields a case read. The writer frames each event by the bytes it
       wrote, so the two agree in a file it produced; where they do not, a
       case that read short or long would otherwise leave every event after
       it decoding from the wrong byte. */
    if (isV2) {
      lv_logSetPosition(payloadStart + evLen);
    }
    /* v2 is plaintext: blockKey stays 0 for the whole stream, so the
       per-event key roll is suppressed. v1 rolls the key to the event
       code (matches the writer's logKey rotation). */
    if (!isV2) {
      lv_blocksSetKey(code);
    }
    count++;
  }
}

void lv_screenRequestUpdate() {
  /* Finally lets update our item in the frontend */
  if (g_lv->isPlaying == TRUE && g_lv->fastForwarding == FALSE) {
    if (g_lv->selectedItemType == 0) {
      lv_updateItem(0, 0, 0, 0, 0, 0, 0, 0, 0);
    } else if (g_lv->selectedItemType == 1) {
      lv_updateItem(1, g_lv->selectedItem, g_lv->bs->item[g_lv->selectedItem].owner, g_lv->bs->item[g_lv->selectedItem].x, g_lv->bs->item[g_lv->selectedItem].y, g_lv->bs->item[g_lv->selectedItem].armour, g_lv->bs->item[g_lv->selectedItem].shells, g_lv->bs->item[g_lv->selectedItem].mines, FALSE);
    } else {
      lv_updateItem(2, g_lv->selectedItem, g_lv->pb->item[g_lv->selectedItem].owner, g_lv->pb->item[g_lv->selectedItem].x, g_lv->pb->item[g_lv->selectedItem].y, g_lv->pb->item[g_lv->selectedItem].armour, 0, 0, g_lv->pb->item[g_lv->selectedItem].inTank);
    }
  }
}

/* Set by lv_screenLogTick when a live feed had no record to read: the tick
   is done and playback is waiting for the feed to grow. Cleared at the top of
   every tick. */
static bool s_logTickAtLiveHead = FALSE;

/* The first tick of a run the log holds no events for. The server names a
   builder's place in every tick he is out of his tank, so in a tick with no
   events every builder is in his tank: without this the last place named
   stayed until the next tick that had events. */
static void lv_screenQuietTick(void) {
  lv_playersLgmZero();
  if (s_eventScan || s_scanGathers) {
    lv_builderTripsScanTick();
  }
}

/* Returns TRUE on log end or snapshot */
bool lv_screenLogTick() {
  bool returnValue = FALSE;
  BYTE code;
  BYTE top = 0;    /* stay 0 if the log runs out partway through a header */
  BYTE bottom = 0;
  unsigned short len = 0;
  /* The tick moves the playhead on, so the lag view's history takes a frame
     at its end. The text dump and the load only read ahead and take none.
     With the lag display off, the Server Check needs the history only for
     its estimate: a recording with log_BuilderCheck records takes none. */
  const bool lagCapture = ((s_lagFeature || (s_scOn && !s_scRecorded)) &&
                           g_lv->isPlaying == TRUE && !s_eventScan && !s_scanGathers);

  bool process = FALSE;
  bool snapshotTick = FALSE;
  s_tickSawShell = FALSE;
  s_tickSawEntityMasks = FALSE;
  s_tickSawServerTick = FALSE;
  s_logTickAtLiveHead = FALSE;
  /* The clocks stop with the log. A tick after the end (the Play button at
     the end of a log, a step key) reads nothing, so it must not move the
     time either: the readout would run on past the end of the recording. */
  if (g_lv->isPlaying == TRUE) {
    g_lv->timeRunning += 20; /* Add 20 ms */
    if (g_lv->gmeStartDelay > 0) {
      g_lv->gmeStartDelay--;
    }
    if (g_lv->gmeLength > 0 && g_lv->gmeStartDelay == 0) {
      g_lv->gmeLength--;
    }
  }
  lv_screenShellsReset(1u);
  if (g_lv->isPlaying == TRUE) {
    switch (g_lv->state) {
    case lv_lr_start:
      /* Read bytes */
      if (logReadBytes(&code, 1) != 1) {
        /* Out of bytes with no LOG_QUIT read. A live feed has caught up with
           its head and waits for the next record. A file was cut short, so
           it ends here as LOG_QUIT would end it, rather than going on to
           switch on a byte it never read on every tick from now on. */
        if (lv_screenSpecIsLiveMode() == FALSE) {
          g_lv->isPlaying = FALSE;
          s_playEnd = LV_PLAY_END_SHORT;
          lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_END_OF_LOG, NULL);
          if (s_eventScan == FALSE && s_scanGathers == FALSE) {
            lv_finished();
          }
          returnValue = TRUE;
        } else {
          s_logTickAtLiveHead = TRUE;
        }
        break;
      }
      switch (code) {
      case LOG_QUIT:
        g_lv->isPlaying = FALSE;
        s_playEnd = LV_PLAY_END_QUIT;
        lv_messageAdd(LV_EVK_GAME, networkStatus, MESSAGE_NETSERVER, STR_LV_END_OF_LOG, NULL);
        /* The text dump and the load read to the end without playback
           having got there, so the host is not told it finished. */
        if (s_eventScan == FALSE && s_scanGathers == FALSE) {
          lv_finished();
        }
        returnValue = TRUE;
        break;
      case LOG_SNAPSHOT:
        /* On a live feed a snapshot is a ring keyframe, which stands in for
           its writer tick. */
        if (lv_wtLiveCounts()) {
          lv_wtCountTick(g_lv->timeRunning, FALSE);
        }
        snapshotTick = TRUE;
        s_snapshotsRead++;
        lv_processSnapshot();
        returnValue = TRUE;
        break;
      case LOG_NOEVENTS:
        logReadBytes(&top, 1);
        g_lv->waitLen = top;
        g_lv->state = lv_lr_shortwait;
        if (g_lv->waitLen == 0) {
          g_lv->waitLen = 1;
        }
        lv_screenQuietTick();
        if (lv_wtLiveCounts()) {
          lv_wtCountWait(g_lv->timeRunning, (uint32_t)g_lv->waitLen);
        }
        break;
      case LOG_NOEVENTS_LONG:
        logReadBytes(&top, 1);
        logReadBytes(&bottom, 1);
        /* Little-endian: the first byte is the low one */
        g_lv->waitLen = (unsigned short) (top | (bottom << 8));

        g_lv->state = lv_lr_longwait;
        if (g_lv->waitLen == 0) {
          g_lv->waitLen = 1;
        }
        lv_screenQuietTick();
        if (lv_wtLiveCounts()) {
          lv_wtCountWait(g_lv->timeRunning, (uint32_t)g_lv->waitLen);
        }
        break;
      case LOG_EVENT:
        logReadBytes(&top, 1);
        len = top;
        process = TRUE;
        break;
      case LOG_EVENT_LONG:
        logReadBytes(&top, 1);
        logReadBytes(&bottom, 1);
        len = (unsigned short) (top | (bottom << 8)); /* little-endian */
        process = TRUE;
        break;
      }
      /* Counted before the block is read, so a log_ServerTick in it anchors
         on a count that includes its own tick. */
      if (process == TRUE && lv_wtLiveCounts()) {
        lv_wtCountTick(g_lv->timeRunning, FALSE);
      }
      break;
    case lv_lr_longwait:
    case lv_lr_shortwait:
      g_lv->waitLen--;
      if (g_lv->waitLen == 0) {
        g_lv->state = lv_lr_start;
      }
      break;
    }
    if (process == TRUE) {
      lv_playersLgmZero();
      lv_screenProcessLog(len);
      if (s_eventScan || s_scanGathers) {
        lv_builderTripsScanTick();
      }
      if (g_lv->centredTank == TRUE) {
        lv_screenFollowCentredTank();
      }
    }
  }
  if (lagCapture) {
    /* A tick that is no game tick takes no frame in the lag view's history
       (s_lagSkipFirstMs): a snapshot, and a block straight after such a
       tick that holds the entity masks or the server tick and no shell. */
    const bool afterSkip = s_lagSkipped &&
                           s_lagSkipLastMs + LV_LAG_ENTRY_MS == g_lv->timeRunning;
    if (snapshotTick ||
        (afterSkip && process == TRUE && !s_tickSawShell &&
         (s_tickSawEntityMasks || s_tickSawServerTick))) {
      if (!afterSkip) {
        s_lagSkipFirstMs = g_lv->timeRunning;
      }
      s_lagSkipLastMs = g_lv->timeRunning;
      s_lagSkipped = TRUE;
      lv_lagNoticeStep();
      return returnValue;
    }
    lv_lagCaptureTick();
    lv_lagNoticeStep();
  }
  return returnValue;
}

/* Put the camera on the followed tank, in native pixels rather than whole
 * map squares.
 *
 * This used to assign xOffset/yOffset straight from lv_playersGetCentredX/Y —
 * which are BYTE map squares — and never touch subPxX/subPxY, so the view
 * could only move in 16-pixel steps: the tank drifted a whole tile off centre
 * and the whole world snapped back the instant it crossed a boundary. One
 * jump per tile of travel, forever, which is exactly the cyclic one-tile jump
 * the reel showed while a round played.
 *
 * Everything needed for the smooth version was already here: the render target
 * carries one spare tile (draw.c sizes it (screenSizeX + 1) * TILE_SIZE_X) and
 * the host already uses subPxX/subPxY as the blit's source origin
 * (lv_screenGetSubOffset -> lvEmbedFrameTexture). Only the sub-tile part was
 * missing. Same defect and same fix as viewCamPixelsF in the map preview
 * widget: derive every value from one un-truncated position.
 *
 * Clamps mirror lv_screenPanToTotalPixels — the whole-tile range is
 * [0, 255 - screenSize] and sub-pixel is forced to zero at the far edge so the
 * trailing edge has no bleed past the rendered tiles.
 *
 * A sub-tile-only move needs no tile re-render: the host re-reads the sub
 * offset every frame and shifts the source rect. wantScreenUpdate is still set
 * because the tank sprites inside the target moved. */
void lv_screenFollowCentredTank(void) {
  int px, py;
  int sizeX, sizeY, maxOffX, maxOffY, maxPxX, maxPxY;
  int camPxX, camPxY, newOffX, newOffY, newSubX, newSubY;

  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return;
  }
  px = lv_playersGetCentredPixelX();
  py = lv_playersGetCentredPixelY();
  if (px < 0 || py < 0) {
    return;
  }

  sizeX = lv_screenGetSizeX();
  sizeY = lv_screenGetSizeY();
  /* Centre the viewport on the tank, in pixels. */
  camPxX = px - lvViewCentrePxX();
  camPxY = py - lvViewCentrePxY();

  maxOffX = 255 - sizeX; if (maxOffX < 0) maxOffX = 0;
  maxOffY = 255 - sizeY; if (maxOffY < 0) maxOffY = 0;
  maxPxX = maxOffX * TILE_SIZE_X;
  maxPxY = maxOffY * TILE_SIZE_Y;
  if (camPxX < 0) camPxX = 0;
  if (camPxY < 0) camPxY = 0;
  if (camPxX > maxPxX) camPxX = maxPxX;
  if (camPxY > maxPxY) camPxY = maxPxY;

  newOffX = camPxX / TILE_SIZE_X;
  newOffY = camPxY / TILE_SIZE_Y;
  newSubX = camPxX - newOffX * TILE_SIZE_X;
  newSubY = camPxY - newOffY * TILE_SIZE_Y;

  /* Compare BEFORE storing, then flag on ANY move, sub-tile included: the
   * host's blit origin comes from a snapshot taken at render time, so a camera
   * move that triggers no re-render would never reach the screen. Matters most
   * for the paused reel, where a focus jump is the only thing moving; during
   * playback the screen is drawn again every tick anyway, so this costs
   * nothing extra. Skipping the flag when nothing moved keeps a paused,
   * unfocused reel fully idle. */
  if ((BYTE)newOffX != g_lv->xOffset || (BYTE)newOffY != g_lv->yOffset ||
      newSubX != g_lv->subPxX || newSubY != g_lv->subPxY) {
    g_lv->xOffset = (BYTE)newOffX;
    g_lv->yOffset = (BYTE)newOffY;
    g_lv->subPxX  = newSubX;
    g_lv->subPxY  = newSubY;
    g_lv->wantScreenUpdate = TRUE;
  }
}

void lv_screenCentreOnSelectedItem() {
  BYTE x;
  BYTE y;
  base b;
  pillbox p;
  if (g_lv->isPlaying == TRUE && g_lv->selectedItemType != 0) {
    if (g_lv->selectedItemType == 2) {
      lv_pillsGetPill(&g_lv->pb, &p, (BYTE) (g_lv->selectedItem+1));
      x = p.x;
      y = p.y;
    } else {
      lv_basesGetBase(&g_lv->bs, &b, (BYTE) (g_lv->selectedItem+1));
      x = b.x;
      y = b.y;
    }
    int cx = (int)x - lvViewCentrePxX() / TILE_SIZE_X;
    int cy = (int)y - lvViewCentrePxY() / TILE_SIZE_Y;
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx + g_lv->screenSizeX > 255) cx = 255 - g_lv->screenSizeX;
    if (cy + g_lv->screenSizeY > 255) cy = 255 - g_lv->screenSizeY;
    BYTE newXOffset = (BYTE)cx;
    BYTE newYOffset = (BYTE)cy;
    lv_screenFirstViewCancel();
    if (newXOffset != g_lv->xOffset || g_lv->yOffset != newYOffset) {
      g_lv->xOffset = newXOffset;
      g_lv->yOffset = newYOffset;
      /* Defer to the flag — see lv_screenPanToTotalPixels: an inline render
       * during input pairs new content with the frame's already-recorded
       * blit offsets (one displaced frame). */
      g_lv->wantScreenUpdate = TRUE;
    }
  }
}

/* Whether the snapshot lv_processSnapshot last decoded carried a world. The
 * recorder's lobby-mode body writes no map runs at all (logSerializeSnapshotBody
 * in log.c), a running-round body always writes at least one, so the run count
 * is what separates the two. */
static bool s_lastSnapshotHadWorld = FALSE;

/* File position of the round's first world snapshot: the kickoff rewrite on a
 * lobby-started log, the opening snapshot otherwise. Palette colours are dealt
 * afresh there and kept everywhere else (lv_playersRebuildTeams), and keying
 * that on the position rather than on the previous decode means a seek back
 * to it deals the same colours the first pass did, while a seek from the
 * lobby straight into mid-game keeps the stored ones. Forgotten with the
 * snapshot store, since the position belongs to one file. */
static bool   s_firstWorldSnapKnown = FALSE;
static size_t s_firstWorldSnapPos = 0;

/* The same answer for the opening snapshot, which the loader consumes before
 * the event stream starts. Set, it means the log opened on a running round and
 * has no lobby in front of it. Both loaders write it as they decode that
 * snapshot, so it needs no separate reset. */
static bool s_openingSnapshotHadWorld = FALSE;

/* Store, with the snapshot at this time, when each slot's tank last died. */
static void lv_snapshotKeepDeathTimes(uint32_t snapTime) {
  uint32_t times[MAX_TANKS];
  int slot;

  for (slot = 0; slot < MAX_TANKS; slot++) {
    times[slot] = g_lv->gameViewHud[slot].deathTimeMs;
  }
  lv_snapshotSetDeathTimes(&g_lv->snap, snapTime, times);
}

/* After a seek has decoded the snapshot at this time again: a tank that is
   destroyed in it died when playback first got here said it did, not at the
   snapshot's own time, which is what the decode stamps on a tank that was
   alive at the time the seek left. The death static plays from this time. */
static void lv_snapshotRestoreDeathTimes(uint32_t snapTime) {
  uint32_t times[MAX_TANKS];
  int slot;

  if (lv_snapshotGetDeathTimes(&g_lv->snap, snapTime, times) == FALSE) {
    return;
  }
  for (slot = 0; slot < MAX_TANKS; slot++) {
    if (g_lv->gameViewHud[slot].alive == false) {
      g_lv->gameViewHud[slot].deathTimeMs = times[slot];
    }
  }
}

bool lv_processSnapshot() {
  bool returnValue = TRUE;
  BYTE data[512];
  BYTE dataLenRaw;
  unsigned int dataLen;
  int len;
  BYTE count = 0;
  BYTE mx, my, px, py, lgmmx, lgmmy, lgmpx, lgmpy, lgmframe, frame;
  bool onBoat;
  char name[64];
  char location[64];
  BYTE numAllies;
  BYTE *allies;
  BYTE pos;
  /* Where this snapshot starts, for the seek store. The teams that go with
     it are stored at the end, once they have been rebuilt, so a seek back
     here restores the colours this snapshot settled on rather than the ones
     that were current before it was decoded. */
  size_t snapPos = lv_logGetCurrentPosition();
  uint32_t snapTime = g_lv->timeRunning;
  BYTE snapKey = lv_blocksGetKey();
  bool worldRead = FALSE;


  /* Read in start delay and time limit */
  logReadBytes((BYTE *) &g_lv->gmeStartDelay, sizeof(int32_t));
  g_lv->gmeStartDelay = ntohl(g_lv->gmeStartDelay);
  logReadBytes((BYTE *) &g_lv->gmeLength , sizeof(int32_t));
  g_lv->gmeLength = ntohl(g_lv->gmeLength);

  /* Read pillboxes, bases and starts */
  if (returnValue == TRUE) {
    len = logReadBytes(&dataLenRaw, 1);
    dataLen = dataLenRaw;
    if (dataLen > sizeof(data)) {
      returnValue = FALSE;
    } else {
      logReadBytes(data, dataLen);
      lv_pillsSetPillNetData(&g_lv->pb, data, dataLen);
    }
  }

  if (returnValue == TRUE) {
    len = logReadBytes(&dataLenRaw, 1);
    dataLen = dataLenRaw;
    if (dataLen > sizeof(data)) {
      returnValue = FALSE;
    } else {
      logReadBytes(data, dataLen);
      lv_basesSetBaseNetData(&g_lv->bs, data, dataLen);
    }
  }
  if (returnValue == TRUE) {
    len = logReadBytes(&dataLenRaw, 1);
    dataLen = dataLenRaw;
    if (dataLen > sizeof(data)) {
      returnValue = FALSE;
    } else {
      logReadBytes(data, dataLen);
      lv_startsSetStartNetData(&g_lv->ss, data, dataLen);
    }
  }
  if (returnValue == TRUE) {
    int numRuns = 0;
    returnValue = lv_mapReadRuns(&g_lv->mp, &numRuns);
    s_lastSnapshotHadWorld = (numRuns > 0);
    worldRead = s_lastSnapshotHadWorld;
  }


  /* Process each player */
  while (count < MAX_TANKS && returnValue == TRUE) {
    logReadBytes(&dataLenRaw, 1);
    dataLen = dataLenRaw;
    if (dataLen == 2) {
      /* Player is not in use */
      lv_playersLeaveGame(count, FALSE);
      // Process the dummy data
      len = logReadBytes(data, 2);
      lv_screenClearTankStock(count);
      /* No player, no living tank: a seek back to before the player joined
         must not leave the slot alive from the later time. */
      g_lv->gameViewHud[count].alive = false;

    } else if (dataLen > sizeof(data)) {
      returnValue = FALSE;
    } else {
      len = logReadBytes(data, dataLen);
      if ((unsigned int)len != dataLen) {
        returnValue = FALSE;
      } else if (dataLen < 12) {
        /* Minimum player record: 2 header + 9 fixed fields + 1 name len byte */
        returnValue = FALSE;
      } else {
        pos = 2;
        mx = data[pos++];
        my = data[pos++];
        lv_utilGetNibbles(data[pos++], &px, &py);
        frame = data[pos++];
        onBoat = data[pos++];
        lgmmx = data[pos++];
        lgmmy = data[pos++];
        lv_utilGetNibbles(data[pos++], &lgmpx, &lgmpy);
        lgmframe = data[pos++];
        /* pos is now 11 — skip the redundant dataLen byte */
        pos++;
        /* Parse player name (pascal string: length byte + chars) */
        if (pos > dataLen || *(data+pos-1) >= sizeof(name)) {
          returnValue = FALSE;
        } else {
          lv_utilPtoCString((char *)(data+pos-1), name);
          pos += *(data+pos-1);
          pos++;
        }
        /* Parse location (pascal string) */
        if (returnValue == TRUE) {
          if (pos > dataLen || *(data+pos-1) >= sizeof(location)) {
            returnValue = FALSE;
          } else {
            lv_utilPtoCString((char *)(data+pos-1), location);
            pos += *(data+pos-1);
          }
        }
        /* Parse allies */
        if (returnValue == TRUE) {
          if (pos >= dataLen) {
            returnValue = FALSE;
          } else {
            numAllies = data[pos];
            pos++;
            if ((unsigned int)(pos + numAllies) > dataLen) {
              returnValue = FALSE;
            } else {
              allies = data+pos;
              /* Snapshot replay does not extract the clientFlags byte in
               * TankSnapshot; default the v1-log accountFlags storage to 0.
               * The flags will be re-set by any subsequent log_PlayerJoined
               * event for this slot. */
              lv_playersSetPlayer(count, name, location, mx ,my, px, py, frame, onBoat, numAllies, allies, FALSE, TRUE, 0);
              /* Tank stocks: shells, mines, armour, trees, on the end of the
                 block after the alliance list. A block that ends with the
                 alliances was written before the recorder carried them, so the
                 slot reads as no stocks rather than a guessed value. */
              pos = (BYTE)(pos + numAllies);
              if ((unsigned int)(pos + 4) <= dataLen) {
                lv_screenSetTankStock(count, data[pos], data[pos+1],
                                      data[pos+2], data[pos+3]);
              } else {
                lv_screenClearTankStock(count);
              }
              /* mx != 0 means the tank is on the map (alive) — the same sentinel
                 the forward log_PlayerLocation path uses. The recorder writes
                 tankGetMX here, which is 0 for a destroyed tank and for
                 nothing else: column 0 is outside the mined border, no tank
                 gets there. Mark the slot alive so a mid-game seed clears the
                 death-static overlay for living tanks. Mark it dead too when
                 mx == 0: a seek back restores this snapshot over whatever the
                 slot was at the later time, and a tank that was dead here must
                 not stay alive because it was alive there. */
              if (mx != 0) {
                g_lv->gameViewHud[count].alive = true;
                g_lv->gameViewHud[count].respawnTimeMs = g_lv->timeRunning;
              } else {
                if (g_lv->gameViewHud[count].alive) {
                  g_lv->gameViewHud[count].deathTimeMs = g_lv->timeRunning;
                }
                g_lv->gameViewHud[count].alive = false;
              }
              /* A snapshot carries (0,0) lgm coords for a man who is aboard/idle
                 (the server's idle sentinel). Only mark him out for a real
                 out-of-tank position; lv_playersSetPlayer above already left
                 lgmIsOut FALSE for the aboard case, matching the forward
                 stream where a boarded man emits no log_LgmLocation. */
              if (lgmmx != 0 || lgmmy != 0) {
                lv_playersUpdateLgm(count, lgmmx, lgmmy, lgmpx, lgmpy,lgmframe);
              }
            }
          }
        }
      }
    }
    count++;
  }

  if (worldRead && s_firstWorldSnapKnown == FALSE) {
    s_firstWorldSnapKnown = TRUE;
    s_firstWorldSnapPos = snapPos;
  }
  /* Unconditional: a snapshot that failed part-way can still have left a
     slot on NO_TEAM_SET (a seek restores that for players the stored teams
     predate), and the rebuild only reads inUse, allies and team, so it is
     safe to run on whatever did load. Callers draw regardless of the return. */
  lv_playersRebuildTeams(!(s_firstWorldSnapKnown && snapPos == s_firstWorldSnapPos));
  lv_playersCopyPTeams(data);
  /* The text dump decodes the log once from the start and never seeks, so
     it stores none. Everything else indexes every snapshot it passes; the
     load plays the whole log once, so the index holds them all. The death
     times go in with a new entry only, as the tallies do (lv_snapshotAdd):
     a seek that restores this snapshot decodes it again with later times in
     hand, and those must not replace the ones of when playback first got
     here. */
  if (s_eventScan == FALSE) {
    bool isNew = lv_snapshotExist(&g_lv->snap, snapPos, snapTime) == FALSE;
    lv_snapshotAdd(&g_lv->snap, snapPos, snapTime, snapKey, data,
                   g_lv->kills, g_lv->deaths);
    if (isNew == TRUE) {
      lv_snapshotKeepDeathTimes(snapTime);
    }
  }
  return returnValue;
}

/*********************************************************
* Walker for total-time computation
*
* Walks the decompressed log byte stream from the current
* position to LOG_QUIT/EOF, counting ticks (20ms each) so
* that the seek bar can show real time/remaining instead of
* a byte-ratio estimate. Saves and restores logPosition and
* the XOR key so it leaves no observable side effects.
*
* Compression makes byte position non-linear in time, and
* event density varies wildly between phases (lobby vs.
* play), so a one-shot scan is the only way to get a stable
* total. The buffer is fully decompressed before this runs,
* so it's just a byte walk.
*********************************************************/

/* Returns bytes-after-code consumed by event 'code' (excluding code byte
 * itself). For variable-length events with a pascal-string payload this
 * peeks the length byte by reading and decrypting it via lv_blocksReadBytes.
 * Returns -1 on read error / unknown event. */
static int walkSkipEventBody(BYTE code) {
  BYTE lenByte;
  int rc;
  switch (code) {
    /* Fixed-size payloads */
    case log_PlayerQuit:
    case log_LostMan:
    case log_AllyLeave:
    case log_PillSetInTank:
    case log_PlayerRejoin:
    case log_PlayerLeaving:
    case log_PlayerDied:
    case log_PlayerReady:
    case log_PlayerUnready:
    case log_MapSkipVote:
    case log_VoiceEveryone:
      /* 1 byte. log_VoiceEveryone is only written to v2 and later logs; it
         is listed for the reason log_Ping is, to keep the table full. */
      { BYTE b; if (logReadBytes(&b, 1) != 1) return -1; }
      return 1;
    case log_PillSetHealth:
      /* Two bytes from v3 on — index and armour — and one before it, where
         the pair shared a byte's nibbles. This walker only ever runs on a
         v0/v1 file (v2 and later are skipped by their framed length), but
         it sizes by the version so it stays right whichever file reaches
         it. */
      if (g_lv->loadedLogVersion >= LOG_VERSION_V3) {
        BYTE b[2]; if (logReadBytes(b, 2) != 2) return -1;
        return 2;
      }
      { BYTE b; if (logReadBytes(&b, 1) != 1) return -1; }
      return 1;
    case log_AllyRequest:
    case log_AllyAccept:
    case log_KillPlayer:
    case log_TeamSet:
    case log_SoundBuild:
    case log_SoundFarm:
    case log_SoundShoot:
    case log_SoundHitTank:
    case log_SoundHitTree:
    case log_SoundHitWall:
    case log_SoundMineLay:
    case log_SoundMineExplode:
    case log_SoundExplosion:
    case log_SoundBigExplosion:
    case log_SoundManDie:
    case log_GameVoteEnd:
    case log_PlayerAccount:
      /* log_PlayerAccount is only written to v2 and later logs; it is listed
         for the reason log_Ping is. */
      { BYTE b[2]; if (logReadBytes(b, 2) != 2) return -1; }
      return 2;
    case log_MapChange:
    case log_BaseSetOwner:
    case log_PillSetOwner:
    case log_PillSetPlace:
    case log_GameVoteStart:
    case log_GameVoteCast:
      { BYTE b[3]; if (logReadBytes(b, 3) != 3) return -1; }
      return 3;
    case log_BaseSetStock:
    case log_LgmLocation:
    case log_Shell:
    case log_GameTimeSet:
    case log_ServerTick:
    case log_PlayerLag:
      /* log_ServerTick's four bytes are the server tick as a big-endian u32,
         and log_PlayerLag's are the player, the RTT and the rewind. Only a v2
         log can carry either; the v1 walker is given the case anyway, for the
         reason it is given one for log_Ping. */
      { BYTE b[4]; if (logReadBytes(b, 4) != 4) return -1; }
      return 4;
    case log_PlayerLocation:
    case log_TankSetStock:
      { BYTE b[5]; if (logReadBytes(b, 5) != 5) return -1; }
      return 5;
    case log_Ping:
    case log_EntityMasks:
      /* A ping is sender + kind + two big-endian u16 coordinates; the masks
         record is three big-endian u16. Six bytes either way. Only v2 logs
         can carry either, but the v1 walker keeps a full table so a future
         re-encoder cannot silently desynchronise the cursor. */
      { BYTE b[6]; if (logReadBytes(b, 6) != 6) return -1; }
      return 6;
    case log_SaveMap:
    case log_LobbyEnter:
    case log_LobbyExit:
    case log_CountdownStart:
    case log_CountdownCancel:
    case log_BalanceApplied:
      return 0;
    /* Variable-length: pascal string trailing the fixed prefix */
    case log_PlayerJoined:
      /* 5 opt bytes + pascal string */
      { BYTE b[5]; if (logReadBytes(b, 5) != 5) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 6 + lenByte;
    case log_ChangeName:
    case log_TankSetModifiers:
      /* 1 opt byte + pascal string (the modifier record's blob is six or
         eight bytes, but it is walked as a pascal string like any other) */
      { BYTE b; if (logReadBytes(&b, 1) != 1) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 2 + lenByte;
    case log_MessageAll:
      /* 1 opt byte + pascal string */
      { BYTE b; if (logReadBytes(&b, 1) != 1) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 2 + lenByte;
    case log_MessagePlayers:
    case log_ServerText:
    case log_RuleSet:
      /* 2 opt bytes + pascal string. The rule record's two bytes are its rule
         index and its blob is always the eight bytes of one value, but both
         are walked the way a text record's are. Only a v2 log can carry a
         rule record; the v1 walker is given the case anyway, for the reason
         it is given one for log_Ping. */
      { BYTE b[2]; if (logReadBytes(b, 2) != 2) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 3 + lenByte;
    case log_EntityChange:
      /* kind + index + on-the-map flag + the item's record as a pascal blob.
         Only v2 logs can carry one, but the v1 walker keeps a full table for
         the reason it keeps one for log_Ping. */
      { BYTE b[3]; if (logReadBytes(b, 3) != 3) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 4 + lenByte;
    case log_ScnAnnounce:
    case log_ScnMarker:
      /* 4 opt bytes + pascal string. The announcement's pair of them is its
         destination and the two bytes of its tick count, the marker's is its
         id, its kind and its own destination, and the marker's blob is always
         the four bytes of a placement; both are walked the way a text
         record's are. Only a v2 log can carry either; the v1 walker is given
         the cases anyway, for the reason it is given one for log_Ping.
         Note: an announcement with a position has two more bytes, across
         and down, after the string (log.c writes them only then). Nothing in
         the unframed bytes says whether they are there, so only the framed
         length can size a positioned line. This case walks the form with no
         position, which is the only form an unframed stream could hold. */
      { BYTE b[4]; if (logReadBytes(b, 4) != 4) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 5 + lenByte;
    case log_ScnStatus:
      /* The destination pair + the countdown's end tick as four big-endian
         bytes, then the line as a pascal string. Only a v2 log can carry
         one; the v1 walker is given the case anyway, for the reason it is
         given one for log_Ping. */
      { BYTE b[6]; if (logReadBytes(b, 6) != 6) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 7 + lenByte;
    case log_ScnScore:
      /* kind + target + the score as four big-endian bytes, then the label as
         a pascal string. */
      { BYTE b[6]; if (logReadBytes(b, 6) != 6) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 7 + lenByte;
    case log_ScnHint:
      /* The ordered bot's slot, then the order's verb as a pascal string.
         Only a v2 log can carry one; the v1 walker is given the case anyway,
         for the reason it is given one for log_Ping. */
      { BYTE b; if (logReadBytes(&b, 1) != 1) return -1; }
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 2 + lenByte;
    case log_ScnPanel: {
      /* panel id + the two destination bytes + the list's length as a
         big-endian u16, then the list. The length is two bytes rather than a
         pascal string's one because a display list runs past what one byte
         counts, so this is the one record the walker cannot size with
         lenByte. Skipped a bufferful at a time for the same reason. */
      BYTE     hdr[5];
      unsigned listLen;
      unsigned left;
      if (logReadBytes(hdr, 5) != 5) return -1;
      listLen = ((unsigned)hdr[3] << 8) | (unsigned)hdr[4];
      left = listLen;
      while (left > 0) {
        BYTE buf[256];
        int  want = (left > sizeof(buf)) ? (int)sizeof(buf) : (int)left;
        if (logReadBytes(buf, want) != want) return -1;
        left -= (unsigned)want;
      }
      return 5 + (int)listLen;
    }
    case log_MessageServer:
    case log_MapSkipApplied:
    case log_MapName:
      /* pascal string only. log_MapName is only written to v2 and later
         logs; it is listed for the reason log_Ping is. */
      if (logReadBytes(&lenByte, 1) != 1) return -1;
      { BYTE buf[256]; rc = lenByte ? logReadBytes(buf, lenByte) : 0;
        if (rc != lenByte) return -1; }
      return 1 + lenByte;
    default:
      return -1;
  }
}

/* Skip a snapshot block. Mirrors lv_processSnapshot's read order without
 * applying any state. When baseX/baseY/numBases are non-NULL and the snapshot
 * carries a base table, the bases' map cells are copied out in blob order —
 * the same 0-based index a log_BaseSetOwner event carries. A snapshot with no
 * bases (any lobby-phase snapshot: the game world doesn't exist yet) leaves
 * the outputs untouched, so a previously extracted table survives. When
 * numRuns is non-NULL it reports how many non-terminator map runs the body
 * carried — none for a lobby snapshot, at least one for a running round. */
static bool walkSkipSnapshotBases(uint8_t *baseX, uint8_t *baseY,
                                  int *numBases, int *numRuns) {
  BYTE buf[512];
  BYTE dlen;
  int32_t hdr;
  BYTE runHead[SIZEOFBMAP_RUN_HEADER];
  int i;
  int runs = 0;

  /* gmeStartDelay + gmeLength */
  if (logReadBytes((BYTE *)&hdr, (int)sizeof(int32_t)) != (int)sizeof(int32_t)) return FALSE;
  if (logReadBytes((BYTE *)&hdr, (int)sizeof(int32_t)) != (int)sizeof(int32_t)) return FALSE;

  /* pills, bases, starts: 1-byte len + len bytes (BYTE max 255 fits in buf) */
  for (i = 0; i < 3; i++) {
    if (logReadBytes(&dlen, 1) != 1) return FALSE;
    if (dlen > 0 && logReadBytes(buf, dlen) != dlen) return FALSE;
    if (i == 1 && numBases != NULL && dlen > 0 && buf[0] > 0) {
      /* Bases blob: [numBases] then 10 bytes per base — x, y, owner, armour,
       * shells, mines, refuelTime, baseTime(2), justStopped (the layout
       * lv_basesSetBaseNetData consumes). Only the cells are kept. */
      int n = buf[0] > MAX_BASES ? MAX_BASES : buf[0];
      int k;
      for (k = 0; k < n; k++) {
        int off = 1 + k * 10;
        if (off + 1 >= (int)dlen) { n = k; break; }
        baseX[k] = buf[off];
        baseY[k] = buf[off + 1];
      }
      *numBases = n;
    }
  }

  /* Map runs: 4-byte header repeating until terminator
   * (datalen==4, y==255, startx==255, endx==255). Non-terminator runs
   * are followed by (datalen - 4) data bytes. */
  for (;;) {
    if (logReadBytes(runHead, SIZEOFBMAP_RUN_HEADER) != SIZEOFBMAP_RUN_HEADER) return FALSE;
    /* Layout: datalen, y, startx, endx (all BYTE per bmapRunHeader) */
    if (runHead[0] == SIZEOFBMAP_RUN_HEADER && runHead[1] == MAP_ARRAY_LAST
        && runHead[2] == MAP_ARRAY_LAST && runHead[3] == MAP_ARRAY_LAST) {
      break;
    }
    {
      int dataBytes = (int)runHead[0] - SIZEOFBMAP_RUN_HEADER;
      if (dataBytes < 0) return FALSE;
      while (dataBytes > 0) {
        int chunk = dataBytes > (int)sizeof(buf) ? (int)sizeof(buf) : dataBytes;
        if (logReadBytes(buf, chunk) != chunk) return FALSE;
        dataBytes -= chunk;
      }
    }
    runs++;
  }
  if (numRuns != NULL) *numRuns = runs;

  /* MAX_TANKS player records: 1-byte len + len bytes (BYTE max 255 fits in buf) */
  for (i = 0; i < MAX_TANKS; i++) {
    if (logReadBytes(&dlen, 1) != 1) return FALSE;
    if (dlen > 0 && logReadBytes(buf, dlen) != dlen) return FALSE;
  }
  return TRUE;
}

/* Playback time (ms) of the world rewrite that ends the lobby — the round's
 * first real frame — computed once at load. 0 when the log has no lobby, so
 * the round runs from tick 0. */
static uint32_t s_gameStartMs = 0;

/* Every name each slot carried this round, collected once at load from the
 * log's own join events. Unlike the live roster this never forgets a player
 * who joined mid-round or quit before the end. */
static char s_slotNames[MAX_TANKS][PLAYER_NAME_LEN];

/* Presentation window: while set, the viewer reports times and seeks against
 * [gameStart, totalTime) instead of the whole file, so a log that sat hours in
 * the lobby reads on the round's own clock. Absolute ms is still what the
 * decoder, the snapshot index and the highlight clips use. */
static bool s_hideLobby = TRUE;

/* Event-stream start position (just past the opening snapshot), recorded at
 * load so later walks (the calibration anchor scan) can re-enter the stream
 * from a known-good position instead of trusting the caller's current one. */
static size_t s_walkStartPos = 0;

/* Read the slot and name out of a log_PlayerJoined (5 opt bytes) or
 * log_ChangeName (1 opt byte) payload and record it in s_slotNames. Entered
 * with the reader just past the event's code byte — and, on v2, past the
 * framed length — and consumes exactly the bytes the matching
 * walkSkipEventBody case would. Last name wins, so a rename replaces the
 * earlier one and a reused slot ends up holding its most recent occupant.
 * Returns FALSE on a short read. */
static bool walkReadSlotName(BYTE code) {
  BYTE opt[5];
  int  optCount = (code == log_PlayerJoined) ? 5 : 1;
  char pstr[256];   /* [len][chars]; `pascal` is an MSVC keyword */
  char name[256];
  int  len;

  if (logReadBytes(opt, optCount) != optCount) return FALSE;
  if (logReadBytes((BYTE *)pstr, 1) != 1) return FALSE;
  len = (unsigned char)pstr[0];
  if (len > 0 && logReadBytes((BYTE *)pstr + 1, len) != len) return FALSE;
  lv_utilPtoCString(pstr, name);
  if (opt[0] < MAX_TANKS && name[0] != '\0') {
    snprintf(s_slotNames[opt[0]], sizeof(s_slotNames[opt[0]]), "%s", name);
  }
  return TRUE;
}

/* Read a log_GameSettings payload — a length byte then that many bytes — into
 * the settings store. Entered with the reader just past the framed length.
 * The last one in the file wins, and the walk keeps going, because a lobby
 * edit writes another event and no settings event follows the round start.
 * Returns FALSE on a short read. */
static bool walkReadGameSettings(void) {
  BYTE blob[LV_GAME_SETTINGS_MAX];
  int  len;

  if (logReadBytes(blob, 1) != 1) return FALSE;
  len = blob[0];
  if (len > 0 && logReadBytes(blob, len) != len) return FALSE;
  lv_screenStoreGameSettings(blob, len);
  return TRUE;
}

/* Read a log_MapName payload — a length byte then the name — over the map
 * name the header gave. Entered with the reader just past the framed length.
 * The last one in the file wins, like the settings. Returns FALSE on a short
 * read. */
static bool walkReadMapName(void) {
  BYTE name[256];
  BYTE lenByte;
  int  len;

  if (logReadBytes(&lenByte, 1) != 1) return FALSE;
  len = lenByte;
  if (len > 0 && logReadBytes(name, len) != len) return FALSE;
  lv_screenStoreMapName(name, len);
  s_mapNameRecord = TRUE;
  return TRUE;
}

/* Read a log_RuleSet payload and add it to the change list at ms when it
 * decodes. Entered with the reader just past the event's code byte — and, on
 * v2, past the framed length — and consumes exactly the bytes the matching
 * walkSkipEventBody case would, whether or not the record decodes. Returns
 * FALSE on a short read. */
static bool walkReadRuleSet(uint32_t ms) {
  BYTE   idx[2];
  BYTE   len;
  BYTE   blob[256];
  int    index;
  double value;

  if (logReadBytes(idx, 2) != 2) return FALSE;
  if (logReadBytes(&len, 1) != 1) return FALSE;
  if (len > 0 && logReadBytes(blob, len) != len) return FALSE;
  if (lv_ruleSetDecode(idx[0], idx[1], len, blob, &index, &value)) {
    lv_ruleChangeAppend(ms, index, value, FALSE);
  }
  return TRUE;
}

/* The index could not take a record. Says so once per recording: a seek
 * past the last record it holds shows the stores as that record left them. */
static void lv_presIndexTruncate(void) {
  if (!s_presIndexTruncated) {
    WB_LOG_WARN(WB_LOG_CAT_LOGVIEWER,
                "scenario display index is full at %d records; a seek past "
                "the last of them shows older panels, scores and markers",
                s_presIndexCount);
  }
  s_presIndexTruncated = TRUE;
}

/* Add a record to the presentation index, growing it as needed. A full
 * index, or one that cannot grow, keeps what it has and sets the truncated
 * flag. */
static void lv_presIndexAdd(uint32_t ms, BYTE code, int key,
                            size_t payloadPos, unsigned short frameLen) {
  if (s_presIndexCount >= s_presIndexCap) {
    int           cap = (s_presIndexCap == 0) ? 256 : s_presIndexCap * 2;
    LvPresRecord *grown;

    if (cap > LV_PRES_INDEX_MAX) {
      cap = LV_PRES_INDEX_MAX;
    }
    if (cap <= s_presIndexCount) {
      lv_presIndexTruncate();
      return;
    }
    grown = (LvPresRecord *)realloc(s_presIndex, (size_t)cap * sizeof(*grown));
    if (grown == NULL) {
      lv_presIndexTruncate();
      return;
    }
    s_presIndex    = grown;
    s_presIndexCap = cap;
  }
  s_presIndex[s_presIndexCount].ms         = ms;
  s_presIndex[s_presIndexCount].code       = code;
  s_presIndex[s_presIndexCount].frameLen   = frameLen;
  s_presIndex[s_presIndexCount].key        = (BYTE)key;
  s_presIndex[s_presIndexCount].payloadPos = payloadPos;
  s_presIndexCount++;
}

/* Key first, then file order: a payload's position only ever grows through
   the file, so it keeps each key's records in the order playback meets
   them. */
static int lv_presRecordCompare(const void *a, const void *b) {
  const LvPresRecord *ra = (const LvPresRecord *)a;
  const LvPresRecord *rb = (const LvPresRecord *)b;

  if (ra->key != rb->key) {
    return (ra->key < rb->key) ? -1 : 1;
  }
  if (ra->payloadPos != rb->payloadPos) {
    return (ra->payloadPos < rb->payloadPos) ? -1 : 1;
  }
  return 0;
}

/* Sort the finished index by key and note where each key's run starts. */
static void lv_presIndexByKey(void) {
  int i;
  int k = 0;

  if (s_presIndexCount > 1) {
    qsort(s_presIndex, (size_t)s_presIndexCount, sizeof(*s_presIndex),
          lv_presRecordCompare);
  }
  for (i = 0; i < s_presIndexCount; i++) {
    while (k <= (int)s_presIndex[i].key) {
      s_presKeyStart[k++] = i;
    }
  }
  while (k <= LV_PRES_KEYS) {
    s_presKeyStart[k++] = s_presIndexCount;
  }
}

/* What one pass over the log at load collects, and which collectors are
 * still reading. Each collector stops where its own read fails, as it did
 * when each one had a pass of its own, and the others read on. */
typedef struct {
  bool     framed;     /* v2 and later: every event carries its length */
  bool     names;      /* slot names, lobby settings and map name */
  bool     rules;      /* log_RuleSet into the rule change list */
  bool     pres;       /* scenario presentation index; framed files only */
  bool     wt;         /* server tick count and anchors; framed files only */
  bool     lag;        /* log_PlayerLag into the lag tracks; framed files only */
  bool     overrun;    /* log_OverrunStats into the overrun track; framed files only */
  bool     slowTick;   /* log_SlowTick into the slow tick track; framed files only */
  bool     botHost;    /* log_BotHostData into the bot host track; framed files only */
  /* Set by walkScanEvents for the block it read, for the server tick count:
     whether it held log_EntityMasks, and its first four-byte log_ServerTick. */
  bool     masks;
  bool     haveTick;
  uint32_t tick;
} LvLoadWalk;

/* Read one event block at ms for every collector still reading. A framed
 * event is read from its payload and the reader then lands on its framed
 * end, so a collector whose read fails stops without moving the others. An
 * unframed event is read by whichever reader knows its code, or skipped by
 * the shared helper, and the XOR key rolls to its code byte; both consume
 * the same bytes, so a failure there ends the walk for everyone. Returns
 * FALSE when the block itself cannot be read. */
static bool walkScanEvents(LvLoadWalk *w, unsigned short numEvents, uint32_t ms) {
  unsigned short i;
  BYTE code;

  w->masks    = FALSE;
  w->haveTick = FALSE;
  w->tick     = 0;
  for (i = 0; i < numEvents; i++) {
    bool named;
    if (logReadBytes(&code, 1) != 1) return FALSE;
    named = (code == log_PlayerJoined || code == log_ChangeName);
    if (w->framed) {
      /* [type][u16 BE payload-length][payload]; blockKey stays 0. */
      BYTE           lenBytes[2];
      unsigned short evLen;
      size_t         payloadPos;
      if (logReadBytes(lenBytes, 2) != 2) return FALSE;
      evLen = (unsigned short)((lenBytes[0] << 8) | lenBytes[1]);
      payloadPos = lv_logGetCurrentPosition();
      if (w->names) {
        /* Settings and map name postdate v0 and v1, so only framed files
           carry them. */
        if (named && !walkReadSlotName(code)) w->names = FALSE;
        if (code == log_GameSettings && !walkReadGameSettings()) w->names = FALSE;
        if (code == log_MapName && !walkReadMapName()) w->names = FALSE;
      }
      if (w->rules && code == log_RuleSet && !walkReadRuleSet(ms)) {
        w->rules = FALSE;
      }
      if (code == log_PlayerLocation && evLen >= 5) {
        BYTE b[5];
        lv_logSetPosition(payloadPos);
        if (logReadBytes(b, 5) == 5) {
          lv_turnReadLocation(ms, b[0], b[1], b[2], (BYTE)(b[4] >> 4));
        }
      }
      if ((code == log_PlayerJoined || code == log_PlayerQuit) && evLen >= 1) {
        BYTE slot;
        lv_logSetPosition(payloadPos);
        if (logReadBytes(&slot, 1) == 1) {
          lv_turnReadGone(ms, slot);
        }
      }
      if (w->lag && code == log_PlayerJoined && evLen >= 1) {
        /* The names collector may have read this payload already. */
        BYTE slot;
        lv_logSetPosition(payloadPos);
        if (logReadBytes(&slot, 1) != 1) {
          w->lag = FALSE;
        } else {
          lv_lagJoinRead(ms, slot);
        }
      }
      if (w->lag && code == log_PlayerLag && evLen >= 4) {
        BYTE b[4];
        if (logReadBytes(b, 4) != 4) {
          w->lag = FALSE;
        } else {
          lv_lagRecordRead(ms, b);
        }
      }
      if (w->overrun && code == log_OverrunStats &&
          !lv_overrunReadPayload(ms, evLen)) {
        w->overrun = FALSE;
      }
      if (w->botHost && code == log_BotHostData) {
        lv_logSetPosition(payloadPos);
        if (!lv_botHostReadPayload(ms, evLen)) {
          w->botHost = FALSE;
        }
      }
      if (code == log_BuilderCheck) {
        /* The Server Check uses the records, and makes no estimate. */
        s_scRecorded = TRUE;
      }
      if (w->slowTick && code == log_SlowTick) {
        SlowTickRecord rec;
        bool ok;
        if (!lv_slowTickReadPayload(evLen, &rec, &ok)) {
          w->slowTick = FALSE;
        } else if (ok) {
          lv_slowTickTrackAdd(&s_slowTickTrack, ms, &rec);
        }
      }
      if (w->pres &&
          (code == log_ScnPanel || code == log_ScnScore ||
           code == log_ScnAnnounce || code == log_ScnMarker ||
           code == log_ScnStatus || code == log_TeamSet)) {
        int key;
        lv_presReadPayload(code, evLen, &s_presPayload);
        key = lv_presCheck(&s_presPayload);
        if (key >= 0) {
          lv_presIndexAdd(ms, code, key, payloadPos, evLen);
        }
      }
      if (w->wt) {
        if (code == log_EntityMasks) {
          w->masks = TRUE;
        } else if (code == log_ServerTick && evLen == 4 && !w->haveTick) {
          BYTE t[4];
          if (logReadBytes(t, 4) != 4) {
            w->wt = FALSE;
          } else {
            w->tick = ((uint32_t)t[0] << 24) | ((uint32_t)t[1] << 16) |
                      ((uint32_t)t[2] << 8)  | (uint32_t)t[3];
            w->haveTick = TRUE;
          }
        }
      }
      lv_logSetPosition(payloadPos + evLen);
    } else {
      if (named) {
        if (!walkReadSlotName(code)) return FALSE;
      } else if (code == log_RuleSet) {
        if (!walkReadRuleSet(ms)) return FALSE;
      } else if (code == log_PlayerLocation) {
        BYTE b[5];
        if (logReadBytes(b, 5) != 5) return FALSE;
        lv_turnReadLocation(ms, b[0], b[1], b[2], (BYTE)(b[4] >> 4));
      } else if (walkSkipEventBody(code) < 0) {
        return FALSE;
      }
      lv_blocksSetKey(code);
    }
  }
  return TRUE;
}

/* Walk the log once, from the event-stream start to LOG_QUIT/EOF, and collect
 * everything the viewer needs before playback:
 *
 *  - the total time. Ticks are counted as the decoder counts them, LOG_QUIT
 *    included: the decoder advances timeRunning before it reads a byte, so the
 *    tick that reads LOG_QUIT ends playback.
 *  - the game start: the time of the first snapshot whose body carries a world,
 *    the rewrite the recorder emits when the lobby ends. 0 when the opening
 *    snapshot the loader consumed already carried one (no lobby ran, and every
 *    snapshot in the stream is a periodic in-game resync) or none is reached.
 *  - every name each slot carried, the last lobby settings and the last map
 *    name. Last one wins, so a rename replaces the earlier name and a reused
 *    slot ends up holding its most recent occupant.
 *  - every log_RuleSet, at the time the decoder applies it: the viewer's
 *    snapshots carry no rules, so a seek back could not otherwise put an
 *    earlier value back. An event block read on the tick that takes playback
 *    to (ticks + 1) * 20 ms lands at that time.
 *  - the scenario presentation index: every panel, score, announcement,
 *    marker, status and team record that passes the checks playback makes,
 *    stamped as a rule change is. Only a framed file can carry these, so an
 *    older one is left with an empty index; a v1 log's log_TeamSet records go
 *    unindexed with them, which costs nothing because such a log has no
 *    panels.
 *  - the writer tick count and every log_ServerTick as an anchor, by the
 *    server-tick section's rules above lv_screenProcessLog. Framed files only.
 *
 * Must be entered at load, while the reader's XOR key still matches the stream
 * start. Saves and restores logPosition + XOR key. */
/* The pass in progress, so the load can run it a slice at a time. */
static struct {
  size_t     savedPos;
  BYTE       savedKey;
  uint64_t   ticks;
  bool       done;
  bool       sawQuit;
  bool       wantStart;
  uint32_t   startMs;
  LvLoadWalk w;
} s_walk;

static void lv_walkLoadBegin(void) {
  memset(&s_walk, 0, sizeof(s_walk));
  s_walk.savedPos  = lv_logGetCurrentPosition();
  s_walk.savedKey  = lv_blocksGetKey();
  s_walk.wantStart = (s_openingSnapshotHadWorld == FALSE);
  s_walk.w.framed  = (g_lv->loadedLogVersion >= LOG_VERSION_V2);
  s_walk.w.names   = TRUE;
  s_walk.w.rules   = TRUE;
  s_walk.w.pres    = s_walk.w.framed;
  s_walk.w.wt      = s_walk.w.framed;
  s_walk.w.lag     = s_walk.w.framed;
  s_walk.w.overrun = s_walk.w.framed;
  s_walk.w.slowTick = s_walk.w.framed;
  s_walk.w.botHost = s_walk.w.framed;

  lv_ruleChangesClear();
  lv_presReset();
  lv_turnReset();
  s_presWalked = TRUE;
  lv_serverTickReset();
  s_wtWalked = TRUE;
  lv_logSetPosition(s_walkStartPos);
  if (s_walk.w.framed) {
    lv_blocksSetKey(0);   /* framed files are plaintext */
  }
}

/* Read on until maxBytes more of the log have gone by or the log ends.
   Returns TRUE once it has ended. */
static bool lv_walkLoadStep(size_t maxBytes) {
  LvLoadWalk *w = &s_walk.w;
  size_t      stop = lv_logGetCurrentPosition() + maxBytes;
  BYTE        code, b1, b2;
  unsigned short waitLen, numEvents;

  while (!s_walk.done && lv_logGetCurrentPosition() < stop) {
    uint32_t ms = (uint32_t)((s_walk.ticks + 1) * 20);
    if (lv_blocksIsEOF() || logReadBytes(&code, 1) != 1) {
      s_walk.done = TRUE;
      break;
    }
    switch (code) {
      case LOG_QUIT:
        s_walk.ticks++;
        s_walk.done = TRUE;
        s_walk.sawQuit = TRUE;
        break;
      case LOG_SNAPSHOT: {
        int numRuns = 0;
        if (!walkSkipSnapshotBases(NULL, NULL, NULL, &numRuns)) { s_walk.done = TRUE; break; }
        if (w->wt) lv_wtCountFileSnapshot();
        s_walk.ticks++;
        if (s_walk.wantStart && numRuns > 0) {
          s_walk.startMs = (uint32_t)(s_walk.ticks * 20);
          s_walk.wantStart = FALSE;
        }
        break;
      }
      case LOG_NOEVENTS:
        if (logReadBytes(&b1, 1) != 1) { s_walk.done = TRUE; break; }
        waitLen = b1 == 0 ? 1 : b1;
        if (w->wt) lv_wtCountWait(ms, waitLen);
        s_walk.ticks += 1 + (uint64_t)waitLen;
        break;
      case LOG_NOEVENTS_LONG:
        if (logReadBytes(&b1, 1) != 1) { s_walk.done = TRUE; break; }
        if (logReadBytes(&b2, 1) != 1) { s_walk.done = TRUE; break; }
        waitLen = (uint16_t)(b1 | (b2 << 8)); /* little-endian */
        if (waitLen == 0) waitLen = 1;
        if (w->wt) lv_wtCountWait(ms, waitLen);
        s_walk.ticks += 1 + (uint64_t)waitLen;
        break;
      case LOG_EVENT:
      case LOG_EVENT_LONG:
        if (logReadBytes(&b1, 1) != 1) { s_walk.done = TRUE; break; }
        if (code == LOG_EVENT_LONG) {
          if (logReadBytes(&b2, 1) != 1) { s_walk.done = TRUE; break; }
          numEvents = (uint16_t)(b1 | (b2 << 8)); /* little-endian */
        } else {
          numEvents = b1;
        }
        if (!walkScanEvents(w, numEvents, ms)) { s_walk.done = TRUE; break; }
        if (w->wt) {
          if (w->masks && !w->haveTick) {
            /* The entity-mask block: no tick of its own. */
            s_wtUndoValid = FALSE;
          } else {
            lv_wtCountTick(ms, !w->haveTick);
          }
          if (w->haveTick) {
            lv_tickAnchorAdd(ms, w->tick, TRUE);
          }
        }
        s_walk.ticks++;
        break;
      default:
        s_walk.done = TRUE;
        break;
    }
  }
  return s_walk.done;
}

static void lv_walkLoadEnd(void) {
  {
    const uint64_t totalMs = s_walk.ticks * 20u;
    g_lv->totalTimeMs = (totalMs > LV_TOTAL_TIME_MAX_MS) ? LV_TOTAL_TIME_MAX_MS
                                                         : (uint32_t)totalMs;
  }
  s_gameStartMs = s_walk.startMs;
  s_logEndsWithQuit = s_walk.sawQuit;
  if (s_walk.w.framed) {
    lv_presIndexByKey();
  }
  s_turnWalked = TRUE;
  lv_logSetPosition(s_walk.savedPos);
  lv_blocksSetKey(s_walk.savedKey);
  /* The whole stream has been read: whatever settings the store holds now are
     the last the file carries, and playback must not put an earlier set back
     in their place. */
  s_gameSettingsWalked = TRUE;
}

/* Put the stores back to what the records up to t left there: clear them,
 * then for each key apply the last of its indexed records at or before t,
 * read from its own payload and stored with the time the index gives it,
 * which is the time playback would have stored. A binary search over each
 * key's run finds it, so the cost follows the number of keys and not the
 * number of records. The index holds only records that passed their checks,
 * so none is checked again. On a feed the index is what playback has read so
 * far, sorted by key here when records were added since the last sort; a
 * feed that has indexed nothing is left alone. Saves and restores
 * logPosition + XOR key. */
static void lv_presRebuild(uint32_t t) {
  size_t savedPos;
  BYTE   savedKey;
  int    k;

  if (g_lv == NULL || (s_presWalked == FALSE && s_presLive == FALSE)) {
    return;
  }
  if (s_presIndexUnsorted) {
    lv_presIndexByKey();
    s_presIndexUnsorted = FALSE;
  }
  lv_presClearStores();
  if (s_presIndexCount == 0) {
    return;
  }
  savedPos = lv_logGetCurrentPosition();
  savedKey = lv_blocksGetKey();
  lv_blocksSetKey(0);   /* the index only holds framed, plaintext files */
  for (k = 0; k < LV_PRES_KEYS; k++) {
    const LvPresRecord *e;
    int                 lo = s_presKeyStart[k];
    int                 hi = s_presKeyStart[k + 1];

    /* The first of this key's records past t. Its run is in file order, so
       its times never go down. */
    while (lo < hi) {
      int mid = lo + (hi - lo) / 2;
      if (s_presIndex[mid].ms <= t) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    if (lo == s_presKeyStart[k]) {
      continue;   /* none at or before t */
    }
    e = &s_presIndex[lo - 1];
    lv_logSetPosition(e->payloadPos);
    lv_presReadPayload(e->code, e->frameLen, &s_presPayload);
    lv_presApply(&s_presPayload, e->key, e->ms);
  }
  lv_logSetPosition(savedPos);
  lv_blocksSetKey(savedKey);
}

/* Log time (ms) at which the round started (the lobby's world rewrite); 0 if
 * no lobby. */
uint32_t lv_screenGameStartMs(void) { return s_gameStartMs; }

static void lv_screenSeekToAbsoluteMs(uint32_t targetTime);
static void lv_screenFastForwardStart(void);
static bool lv_screenFastForwardSome(uint32_t targetTime, uint32_t maxTicks);
static void lv_screenFastForwardFinish(void);

/* Start of the presented window in absolute log ms; 0 when the window is the
 * whole file (feature off, no lobby marker, degenerate log, or a live feed). */
static uint32_t lv_windowStartMs(void) {
  if (s_hideLobby == FALSE) return 0;
  if (lv_screenSpecIsLiveMode()) return 0;
  if (g_lv == NULL) return 0;
  if (s_gameStartMs == 0 || s_gameStartMs >= g_lv->totalTimeMs) return 0;
  return s_gameStartMs;
}

/* Length of the presented window in ms; 0 when nothing is loaded. */
static uint32_t lv_windowLenMs(void) {
  uint32_t start = lv_windowStartMs();
  if (g_lv == NULL || g_lv->totalTimeMs <= start) return 0;
  return g_lv->totalTimeMs - start;
}

/* With the lobby hidden, a freshly loaded log opens at game start so 00:00, the
 * first rendered frame and Play all agree. No-op when the window is the whole
 * file. */
static void lv_screenParkAtWindowStart(void) {
  uint32_t start = lv_windowStartMs();
  if (start > 0) {
    lv_screenSeekToAbsoluteMs(start);
  }
}

/* Scan one framed LOG_EVENT frame for base-ownership gains, counting matches of
 * (cell, owner) for the two anchors and latching each anchor's time when its
 * ordinal is reached. Base positions are static per round, so the cell is
 * resolved from the base index via the caller-maintained table (parsed from
 * the log's own snapshots — the loaded lobby snapshot has no bases, so
 * g_lv->bs cannot be used here). */
static bool walkScanBaseOwners(unsigned short numEvents, uint32_t frameMs,
                               const uint8_t *baseX, const uint8_t *baseY,
                               int numBases,
                               uint8_t xE, uint8_t yE, uint8_t ownerE, int ordE,
                               uint8_t xL, uint8_t yL, uint8_t ownerL, int ordL,
                               int *cntE, uint32_t *msE, bool *haveE,
                               int *cntL, uint32_t *msL, bool *haveL) {
  unsigned short i;
  for (i = 0; i < numEvents; i++) {
    BYTE code, lenBytes[2];
    unsigned short evLen;
    size_t payloadStart;
    if (logReadBytes(&code, 1) != 1) return FALSE;
    if (logReadBytes(lenBytes, 2) != 2) return FALSE;
    evLen = (unsigned short)((lenBytes[0] << 8) | lenBytes[1]);
    payloadStart = lv_logGetCurrentPosition();
    if (code == log_BaseSetOwner && evLen >= 2) {
      BYTE idx, owner;
      if (logReadBytes(&idx, 1) == 1 && logReadBytes(&owner, 1) == 1 &&
          owner < MAX_TANKS && idx < numBases) {
        uint8_t bx = baseX[idx], by = baseY[idx];
        if (!*haveE && bx == xE && by == yE && owner == ownerE &&
            ++(*cntE) == ordE) { *msE = frameMs; *haveE = true; }
        if (!*haveL && bx == xL && by == yL && owner == ownerL &&
            ++(*cntL) == ordL) { *msL = frameMs; *haveL = true; }
      }
    }
    lv_logSetPosition(payloadStart + evLen);
  }
  return TRUE;
}

/* Calibration anchors: return the playback ms of two base-ownership gains,
 * each identified as the ordinal-th gain at cell (x,y) by `owner`. Pairs the
 * attribution track's first/last base captures to their real scrubber times so
 * the tick->ms line can be fitted. Ordinal + owner matching pins the exact
 * event: allied captures are recorded in the track too (ATTR_CAP_ALLY), so
 * before game over every owner<MAX_TANKS gain has a matching capture record —
 * but the game-over handover re-assigns every base to the winner with no
 * record, so "last gain at this cell" can be a later event than the track's
 * last capture (observed inflating the fitted slope ~10%). v2 and later only
 * (framed events); false otherwise or if either anchor is missing. Walks from
 * the recorded event-stream start; saves and restores position + key.
 *
 * Base index -> cell resolution comes from the log's own snapshots: the walk
 * is seeded from g_lv->bs (covers a no-lobby log whose only base table is the
 * opening snapshot, consumed before the stream start) and updated from every
 * snapshot it passes. A lobby-started log's opening snapshot has NO bases —
 * the game world doesn't exist yet — so the table only appears in the first
 * in-game snapshot, which the walk reaches before any capture event can. */
bool lv_walkFindBaseOwnerTimes(uint8_t xE, uint8_t yE, uint8_t ownerE, int ordE,
                               uint8_t xL, uint8_t yL, uint8_t ownerL, int ordL,
                               uint32_t *outMsE, uint32_t *outMsL) {
  size_t   savedPos;
  BYTE     savedKey;
  uint64_t ticks = 0;
  bool     done = FALSE, haveE = FALSE, haveL = FALSE;
  uint32_t msE = 0, msL = 0;
  int      cntE = 0, cntL = 0;
  BYTE     code, b1, b2;
  unsigned short waitLen, numEvents;
  uint8_t  baseX[MAX_BASES], baseY[MAX_BASES];
  int      numBases = 0;
  int      i;

  if (ordE <= 0 || ordL <= 0) return FALSE;

  /* Framed events only: walkScanBaseOwners steps by the framed length, so
     v2 and every version after it, and nothing older. */
  if (g_lv == NULL || g_lv->loadedLogVersion < LOG_VERSION_V2) return FALSE;
  savedPos = lv_logGetCurrentPosition();
  savedKey = lv_blocksGetKey();
  lv_logSetPosition(s_walkStartPos);
  lv_blocksSetKey(0);   /* v2 and later are plaintext (identity de-XOR) */

  /* Seed from the loaded base table (empty on a lobby-started log). */
  for (i = 0; i < (int)lv_basesGetNumBases(&g_lv->bs) && i < MAX_BASES; i++) {
    base bi;
    lv_basesGetBase(&g_lv->bs, &bi, (BYTE)(i + 1));
    baseX[i] = bi.x;
    baseY[i] = bi.y;
    numBases = i + 1;
  }

  while (!done && !lv_blocksIsEOF()) {
    if (logReadBytes(&code, 1) != 1) break;
    switch (code) {
      case LOG_QUIT:
        done = TRUE;
        break;
      case LOG_SNAPSHOT:
        if (!walkSkipSnapshotBases(baseX, baseY, &numBases, NULL)) { done = TRUE; break; }
        ticks++;
        break;
      case LOG_NOEVENTS:
        if (logReadBytes(&b1, 1) != 1) { done = TRUE; break; }
        waitLen = b1 == 0 ? 1 : b1;
        ticks += 1 + (uint64_t)waitLen;
        break;
      case LOG_NOEVENTS_LONG:
        if (logReadBytes(&b1, 1) != 1) { done = TRUE; break; }
        if (logReadBytes(&b2, 1) != 1) { done = TRUE; break; }
        waitLen = (uint16_t)(b1 | (b2 << 8)); /* little-endian */
        if (waitLen == 0) waitLen = 1;
        ticks += 1 + (uint64_t)waitLen;
        break;
      case LOG_EVENT:
        if (logReadBytes(&b1, 1) != 1) { done = TRUE; break; }
        numEvents = b1;
        ticks++;
        if (!walkScanBaseOwners(numEvents, (uint32_t)(ticks * 20),
                                baseX, baseY, numBases,
                                xE, yE, ownerE, ordE, xL, yL, ownerL, ordL,
                                &cntE, &msE, &haveE,
                                &cntL, &msL, &haveL)) { done = TRUE; break; }
        break;
      case LOG_EVENT_LONG:
        if (logReadBytes(&b1, 1) != 1) { done = TRUE; break; }
        if (logReadBytes(&b2, 1) != 1) { done = TRUE; break; }
        numEvents = (uint16_t)(b1 | (b2 << 8)); /* little-endian */
        ticks++;
        if (!walkScanBaseOwners(numEvents, (uint32_t)(ticks * 20),
                                baseX, baseY, numBases,
                                xE, yE, ownerE, ordE, xL, yL, ownerL, ordL,
                                &cntE, &msE, &haveE,
                                &cntL, &msL, &haveL)) { done = TRUE; break; }
        break;
      default:
        done = TRUE;
        break;
    }
  }

  lv_logSetPosition(savedPos);
  lv_blocksSetKey(savedKey);
  if (haveE && haveL) { *outMsE = msE; *outMsL = msL; return TRUE; }
  return FALSE;
}

/* A string field copied into dst, cut to cap and terminated. Missing, or not
 * a string, reads as "". */
static void lv_scriptsCopyString(char *dst, size_t cap, const cJSON *obj,
                                 const char *key) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);

  dst[0] = '\0';
  if (cJSON_IsString(v) && v->valuestring != NULL) {
    snprintf(dst, cap, "%s", v->valuestring);
  }
}

/* A map square coordinate or size: a whole number from 0 to 255, and nothing
 * else. FALSE for a missing key, another type, a fraction or a value out of
 * range. */
static bool lv_scriptsSquare(const cJSON *obj, const char *key, uint8_t *out) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
  double       d;

  if (!cJSON_IsNumber(v)) return FALSE;
  d = v->valuedouble;
  if (!(d >= 0.0 && d <= 255.0) || d != (double)(int)d) return FALSE;
  *out = (uint8_t)d;
  return TRUE;
}

/*********************************************************
*NAME:          lv_scriptsParse
*PURPOSE:
*  Fills out from a recording's scripts.json text. The text
*  is untrusted: it is parsed with its length, only version
*  1 is read, every count stops at its array, every string
*  is cut to its buffer, a rule this build cannot name or
*  whose value is not a finite number is skipped, and a
*  region whose rectangle is not four whole numbers from 0
*  to 255, is empty or runs off the 256-square map is
*  skipped. Anything that is not a JSON object of version 1
*  leaves out all zero with present FALSE.
*********************************************************/
static void lv_scriptsParse(LvScripts *out, const char *text, size_t len) {
  cJSON       *root;
  const cJSON *v;
  const cJSON *item;

  memset(out, 0, sizeof(*out));
  if (text == NULL || len == 0) return;

  root = cJSON_ParseWithLength(text, len);
  if (!cJSON_IsObject(root)) {
    cJSON_Delete(root);
    return;
  }
  v = cJSON_GetObjectItemCaseSensitive(root, "version");
  if (!cJSON_IsNumber(v) || v->valuedouble != 1.0) {
    cJSON_Delete(root);
    return;
  }

  lv_scriptsCopyString(out->map, sizeof(out->map), root, "map");
  out->modsEnabled =
      cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "mods_enabled"))
          ? TRUE : FALSE;

  v = cJSON_GetObjectItemCaseSensitive(root, "rules");
  if (cJSON_IsObject(v)) {
    cJSON_ArrayForEach(item, v) {
      int index;
      if (out->ruleCount >= SIM_RULE_COUNT) break;
      if (item->string == NULL || !cJSON_IsNumber(item)) continue;
      /* 1e999 parses as a number and is infinite. */
      if (!isfinite(item->valuedouble)) continue;
      index = simRulesRuleIndex(item->string);
      if (index < 0) continue;
      out->rules[out->ruleCount].index = index;
      out->rules[out->ruleCount].value = item->valuedouble;
      out->ruleCount++;
    }
  }

  v = cJSON_GetObjectItemCaseSensitive(root, "regions");
  if (cJSON_IsArray(v)) {
    cJSON_ArrayForEach(item, v) {
      LvScriptRegion *r;
      uint8_t         x, y, w, h;
      if (out->regionCount >= LV_SCRIPTS_REGIONS_MAX) break;
      if (!cJSON_IsObject(item)) continue;
      if (!lv_scriptsSquare(item, "x", &x) || !lv_scriptsSquare(item, "y", &y) ||
          !lv_scriptsSquare(item, "w", &w) || !lv_scriptsSquare(item, "h", &h)) {
        continue;
      }
      /* A rectangle has to cover at least one square and stay on the
         256-square map. */
      if (w == 0 || h == 0 || (int)x + (int)w > 256 || (int)y + (int)h > 256) {
        continue;
      }
      r = &out->regions[out->regionCount];
      lv_scriptsCopyString(r->name, sizeof(r->name), item, "name");
      lv_scriptsCopyString(r->file, sizeof(r->file), item, "file");
      r->x = x;
      r->y = y;
      r->w = w;
      r->h = h;
      out->regionCount++;
    }
  }

  v = cJSON_GetObjectItemCaseSensitive(root, "scripts");
  if (cJSON_IsArray(v)) {
    cJSON_ArrayForEach(item, v) {
      LvScriptRow *s;
      const cJSON *manifest;
      if (out->count >= LV_SCRIPTS_MAX) break;
      if (!cJSON_IsObject(item)) continue;
      s = &out->scripts[out->count];
      lv_scriptsCopyString(s->file, sizeof(s->file), item, "file");
      lv_scriptsCopyString(s->source, sizeof(s->source), item, "source");
      lv_scriptsCopyString(s->kind, sizeof(s->kind), item, "kind");
      manifest = cJSON_GetObjectItemCaseSensitive(item, "manifest");
      /* A manifest that is not an object leaves both "". */
      lv_scriptsCopyString(s->name, sizeof(s->name), manifest, "name");
      lv_scriptsCopyString(s->description, sizeof(s->description), manifest,
                           "description");
      out->count++;
    }
  }

  out->present = TRUE;
  cJSON_Delete(root);
}

/* The open source's scripts.json into g_lv->scripts, which it clears first.
 * Called straight after the blocks source is set up, whether or not that
 * worked, so a load never leaves the last recording's scripts behind. */
static void lv_scriptsLoadFromBlocks(void) {
  size_t      len  = 0;
  const char *text = lv_blocksGetScriptsJson(&len);

  lv_scriptsParse(&g_lv->scripts, text, len);
}

/* Read the map name of the log header: one length byte, then that many name
 * bytes. The length byte can state up to 255 and the field holds 63, so all
 * the stated bytes are read into a local buffer, which leaves the read
 * position on the byte after the name, and the name is cut to the field when
 * it is stored. An empty name is valid (display-only field; the map data lives
 * in the snapshot body) and is not read at all, because a zero-length read
 * returns -1. Returns FALSE when the log ends inside the name. */
static bool lv_logReadHeaderMapName(void) {
  BYTE name[256];
  BYTE dataLen = 0;
  int len;

  logReadBytes(&dataLen, 1);
  if (dataLen > 0) {
    len = logReadBytes(name, dataLen);
    if (len != dataLen) {
      g_lv->mapName[0] = '\0';
      return FALSE;
    }
  }
  lv_screenStoreMapName(name, dataLen);
  return TRUE;
}

// Memory size in MB
bool lv_logLoad(char *fileName, int memoryBufferSize) {
  char id[LENGTH_ID+1]; /* The map ID Should read "BMAPBOLO" */
  BYTE dataLen;
  BYTE logVersion;    /* Version of the map file */
  bool returnValue = TRUE;
  int len;
  BYTE ip[4];

  lv_snapshotDestroy(&g_lv->snap);
  g_lv->snap = lv_snapshotCreate();
  s_firstWorldSnapKnown = FALSE;
  g_lv->timeRunning = 0;
  lv_ruleChangesClear();
  lv_serverTickReset();
  lv_presReset();
  lv_turnReset();
  lvRosterClear(&s_roster);
  lvLobbyMapClear(&s_lobbyMap);
  memset(g_lv->kills,        0, sizeof(g_lv->kills));
  memset(g_lv->deaths,       0, sizeof(g_lv->deaths));
  memset(g_lv->gameViewHud,  0, sizeof(g_lv->gameViewHud));
  memset(g_lv->tankInv,      0, sizeof(g_lv->tankInv));

  returnValue = lv_blocksCreate(fileName, memoryBufferSize);
  lv_scriptsLoadFromBlocks();
  if (returnValue == TRUE) {
    len = logReadBytes((BYTE *)id, LENGTH_ID);
    if (len != LENGTH_ID || strncmp(id,"WBOLOMOV", LENGTH_ID) != 0) {
      returnValue = FALSE;
    }
  }
  if (returnValue == TRUE) {
    len = logReadBytes(&logVersion, 1);
    if (len <= 0) {
      returnValue = FALSE;
    } else if (logVersion <= LOG_VERSION_V3) {
      /* Every version up to the newest one loads: v0 and v1 XOR'd, v2 and
         v3 plaintext and framed, and the readers below take the version
         the file states rather than assuming the newest. */
      g_lv->loadedLogVersion = logVersion;
    } else {
      returnValue = FALSE;
    }
  }

  /* Read map name */
  if (returnValue == TRUE) {
    returnValue = lv_logReadHeaderMapName();
  }

  /* Read game type, mines, ai, password, max players */
  if (returnValue == TRUE) {
    logReadBytes(&g_lv->gt, 1);
    logReadBytes(&g_lv->allowHiddenMines, 1);
    logReadBytes(&g_lv->ai, 1);
    { BYTE tmp; logReadBytes(&tmp, 1); g_lv->usePassword = tmp; }
    logReadBytes(&g_lv->maxPlayers, 1);
    logReadBytes(&g_lv->versionMajor, 1);
    logReadBytes(&g_lv->versionMinor, 1);
    logReadBytes(&g_lv->versionRevision, 1);
    logReadBytes(ip, 4);
    snprintf(g_lv->serverIP, sizeof(g_lv->serverIP), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    logReadBytes((BYTE *) &g_lv->serverPort, sizeof(unsigned short));
    g_lv->serverPort = ntohs(g_lv->serverPort);
    logReadBytes((BYTE *) &g_lv->gmeCreateTime, sizeof(int32_t));
    g_lv->gmeCreateTime = ntohl(g_lv->gmeCreateTime);
    len = logReadBytes((BYTE *) &g_lv->wbnKey, 32);
    if (len != 32) {
      returnValue = FALSE;
    }
  }

  /* v2 and later are plaintext: blockKey stays 0 (identity de-XOR). v0/v1
     seed the rolling key from the low byte of the game create time. */
  lv_blocksSetKey(g_lv->loadedLogVersion >= LOG_VERSION_V2
                      ? 0
                      : (BYTE) (g_lv->gmeCreateTime & 0xFF));
  len = logReadBytes(&dataLen, 1);
  if (len != 1 || dataLen != LOG_SNAPSHOT) {
    returnValue = FALSE;
  } else {
    returnValue = lv_processSnapshot();
    /* Latch whether the opening snapshot carried a world, before anything else
     * can decode another one. That is what tells lv_walkLoad whether a
     * lobby ran in front of the event stream. */
    s_openingSnapshotHadWorld = s_lastSnapshotHadWorld;
  }

  g_lv->logLoaded = returnValue;
  return returnValue;
}

/* Opening a log runs in stages, a step at a time, so a host can draw a frame
 * between steps and show how far it has got:
 *
 *  - unzip: decompress the whole of log.dat, so the size is known.
 *  - scan: the one pass that collects the total time, game start, names, rule
 *    changes, presentation index and server ticks (lv_walkLoadBegin).
 *  - play: play the whole log once, so playback indexes every snapshot it
 *    passes and posts every line it reads to the events panel. Afterwards a
 *    seek anywhere restores from the snapshot just before its target, and the
 *    panel already holds the lines of any stretch it skips. It stops a tick
 *    short of the end, because the tick that reads LOG_QUIT finishes the log
 *    and the viewer must not open finished, then goes back to the start.
 *
 * Each step does a few milliseconds of work. */
#define LV_LOAD_UNZIP_BYTES ((size_t)1024 * 1024)
#define LV_LOAD_SCAN_BYTES  ((size_t)1024 * 1024)
#define LV_LOAD_PLAY_TICKS  20000u

static bool        s_loadActive  = FALSE;
static LvLoadStage s_loadStage   = LV_LOAD_UNZIP;
static uint32_t    s_loadPlayTo  = 0;
static bool        s_loadPlaying = FALSE;

static void lv_screenHoverBaseReset(void);

/* Drop the previous log and everything that belongs to it. */
static void lv_screenLoadPrepare(void) {
  s_loadActive = FALSE;
  s_playEnd = LV_PLAY_END_NONE;
  s_snapshotsRead = 0;
  s_logEndsWithQuit = FALSE;
  /* The old recording's base hover, so its selection cannot come back. */
  lv_screenHoverBaseReset();
  lv_blocksDestroy();
  lv_screenDestroy();
  lv_screenSetup();
  /* Drop the previous log's names before anything can read them back. */
  memset(s_slotNames, 0, sizeof(s_slotNames));
  /* And its event lines, before the load posts this one's. */
  lv_windowRemoveEvents();
}

/* After the header and opening snapshot: start the steps, or on a failure
   leave no rules or presentation from the previous log behind. */
static bool lv_screenLoadStarted(bool loaded) {
  if (loaded == FALSE) {
    /* The last log's rules must not outlive it. */
    lv_rulesRefresh();
    lv_presRebuild(g_lv->timeRunning);
    return FALSE;
  }
  s_loadActive = TRUE;
  s_loadStage = LV_LOAD_UNZIP;
  s_loadPlaying = FALSE;
  return TRUE;
}

bool lv_screenLoadMapBegin(char *fileName, int memoryBufferSize) {
  lv_screenLoadPrepare();
  return lv_screenLoadStarted(lv_logLoad(fileName, memoryBufferSize));
}

/* The play stage also gathers what only a decode of the whole log can tell:
 * the builder trips, every player the log has had with his team, and the map
 * a lobby chose when the log has no log_MapName record. s_scanGathers is set
 * for the stage. The play disturbs some things the seek back to the start
 * does not rebuild; this keeps them so the end of the stage can put them
 * back as the loader set them. */
static struct {
  BYTE     xOffset;
  BYTE     yOffset;
  int      subPxX;
  int      subPxY;
  BYTE     cameraSlot;
  BYTE     selectedItem;
  BYTE     selectedItemType;
  TankMods tankMods[MAX_TANKS];
} s_loadView;

static void lv_screenLoadGatherBegin(void) {
  /* The view the loader chose. The decoder moves the camera slot when the
     followed player leaves, and the play must not choose the opening view. */
  s_loadView.xOffset          = g_lv->xOffset;
  s_loadView.yOffset          = g_lv->yOffset;
  s_loadView.subPxX           = g_lv->subPxX;
  s_loadView.subPxY           = g_lv->subPxY;
  s_loadView.cameraSlot       = g_lv->cameraSlot;
  s_loadView.selectedItem     = g_lv->selectedItem;
  s_loadView.selectedItemType = g_lv->selectedItemType;
  memcpy(s_loadView.tankMods, g_lv->tankMods, sizeof(s_loadView.tankMods));
  lv_builderTripsReset();
  lvRosterClear(&s_roster);
  lvLobbyMapClear(&s_lobbyMap);
  lv_rosterTakePlayers();
  s_scanGathers = TRUE;
}

static void lv_screenLoadGatherEnd(void) {
  s_scanGathers = FALSE;
  lv_rosterTakePlayers();
  lv_builderTripsScanEnd();
  /* The header of a log that opens in a lobby names the map the lobby
     opened with, which is the map of the round before when the host then
     chose another. A log_MapName record names the map that was played. An
     older log has none, and there the lobby's own text is the fallback. */
  if (s_mapNameRecord == FALSE && s_lobbyMap.known &&
      strcmp(g_lv->mapName, s_lobbyMap.name) != 0) {
    snprintf(g_lv->mapName, sizeof(g_lv->mapName), "%s", s_lobbyMap.name);
    lv_frontEndSetGameInformation(FALSE, g_lv->versionMajor, g_lv->versionMinor, g_lv->versionRevision, g_lv->mapName, g_lv->gt, g_lv->allowHiddenMines, g_lv->ai, g_lv->gmeStartDelay, g_lv->gmeLength, g_lv->wbnKey, g_lv->gmeCreateTime);
  }
  if (g_lv->timeRunning == 0) {
    return;
  }
  /* Tallies and stocks the decoder only ever adds to; the seek below
     restores the tallies from the snapshot index. */
  memset(g_lv->gameViewHud, 0, sizeof(g_lv->gameViewHud));
  memset(g_lv->tankInv,     0, sizeof(g_lv->tankInv));
  memcpy(g_lv->tankMods, s_loadView.tankMods, sizeof(g_lv->tankMods));
  /* A lobby snapshot carries no map, and a snapshot leaves the on-map flags
     of pillboxes, bases and starts to the event stream. The loader read the
     opening snapshot into empty ones (lv_screenSetup), so the return does
     too; otherwise the lobby would open on the finished round's map. */
  lv_mapDestroy(&g_lv->mp);
  lv_mapCreate(&g_lv->mp);
  lv_pillsDestroy(&g_lv->pb);
  lv_pillsCreate(&g_lv->pb);
  lv_startsDestroy(&g_lv->ss);
  lv_startsCreate(&g_lv->ss);
  lv_basesDestroy(&g_lv->bs);
  lv_basesCreate(&g_lv->bs);
  lv_screenSeekToAbsoluteMs(0);
  g_lv->xOffset          = s_loadView.xOffset;
  g_lv->yOffset          = s_loadView.yOffset;
  g_lv->subPxX           = s_loadView.subPxX;
  g_lv->subPxY           = s_loadView.subPxY;
  g_lv->cameraSlot       = s_loadView.cameraSlot;
  g_lv->selectedItem     = s_loadView.selectedItem;
  g_lv->selectedItemType = s_loadView.selectedItemType;
  g_lv->wantScreenUpdate = TRUE;
}

int lv_screenLoadStep(void) {
  if (s_loadActive == FALSE) {
    return -1;
  }
  switch (s_loadStage) {
  case LV_LOAD_UNZIP:
    if (lv_logDecompressSome(LV_LOAD_UNZIP_BYTES)) {
      s_walkStartPos = lv_logGetCurrentPosition();
      lv_walkLoadBegin();
      s_loadStage = LV_LOAD_SCAN;
    }
    return 1;
  case LV_LOAD_SCAN:
    if (lv_walkLoadStep(LV_LOAD_SCAN_BYTES)) {
      lv_walkLoadEnd();
      /* Set the game information up */
      lv_frontEndSetGameInformation(FALSE, g_lv->versionMajor, g_lv->versionMinor, g_lv->versionRevision, g_lv->mapName, g_lv->gt, g_lv->allowHiddenMines, g_lv->ai, g_lv->gmeStartDelay, g_lv->gmeLength, g_lv->wbnKey, g_lv->gmeCreateTime);
      g_lv->isPlaying = TRUE;
      lv_screenUpdateView(redraw);
      g_lv->state = lv_lr_start;
      lv_rulesRefresh();
      lv_presRebuild(g_lv->timeRunning);
      s_loadPlayTo = (g_lv->totalTimeMs > 20) ? g_lv->totalTimeMs - 20 : 0;
      /* The text dump (s_observer) plays the log itself from its first
         byte, and must see each record once: its load does not play. */
      s_loadPlaying = (s_loadPlayTo > g_lv->timeRunning && s_observer == NULL);
      lv_screenLoadGatherBegin();
      if (s_loadPlaying) {
        lv_screenFastForwardStart();
      }
      s_loadStage = LV_LOAD_PLAY;
    }
    return 1;
  case LV_LOAD_PLAY:
  default:
    if (s_loadPlaying) {
      if (!lv_screenFastForwardSome(s_loadPlayTo, LV_LOAD_PLAY_TICKS)) {
        return 1;
      }
      lv_screenFastForwardFinish();
    }
    lv_screenLoadGatherEnd();
    lv_screenParkAtWindowStart();
    s_loadActive = FALSE;
    return 0;
  }
}

void lv_screenLoadProgress(LvLoadStage *stage, float *fraction) {
  double f = 0.0;

  switch (s_loadStage) {
  case LV_LOAD_UNZIP: {
    size_t expected = lv_logExpectedSize();
    if (expected > 0) {
      f = (double)lv_logGetTotalSize() / (double)expected;
    }
    break;
  }
  case LV_LOAD_SCAN: {
    size_t total = lv_logGetTotalSize();
    if (total > s_walkStartPos) {
      f = (double)(lv_logGetCurrentPosition() - s_walkStartPos) /
          (double)(total - s_walkStartPos);
    }
    break;
  }
  case LV_LOAD_PLAY:
  default:
    f = (s_loadPlayTo > 0) ? (double)g_lv->timeRunning / (double)s_loadPlayTo : 1.0;
    break;
  }
  if (f < 0.0) f = 0.0;
  if (f > 1.0) f = 1.0;
  *stage = s_loadStage;
  *fraction = (float)f;
}

/*********************************************************
*NAME:          lv_screenLoadMap
*AUTHOR:        John Morrison
*CREATION DATE: 29/10/98
*LAST MODIFIED: 11/11/00
*PURPOSE:
*  Loads a map. Returns if it was sucessful reading the
*  map or not.
*
*ARGUMENTS:
*********************************************************/
bool lv_screenLoadMap(char *fileName, int memoryBufferSize) {
  if (lv_screenLoadMapBegin(fileName, memoryBufferSize) == FALSE) {
    return FALSE;
  }
  while (lv_screenLoadStep() > 0) {
  }
  return TRUE;
}


/*********************************************************
*NAME:          lv_logLoadCommon
*PURPOSE:
*  Decodes the log header and opening snapshot from the
*  already-set-up blocks source. Resets the per-log g_lv
*  fields, reads the WBOLOMOV header, seeds the block key,
*  processes the opening snapshot, and records the result in
*  g_lv->logLoaded. The caller must have set up the blocks
*  source first (lv_blocksCreateFromMemory for a .wbv zip, or
*  lv_blocksBeginStream + lv_blocksAppendBytes for a stream).
*********************************************************/
static bool lv_logLoadCommon(void) {
  char id[LENGTH_ID+1];
  BYTE dataLen;
  BYTE logVersion;
  bool returnValue = TRUE;
  int len;
  BYTE ip[4];

  lv_snapshotDestroy(&g_lv->snap);
  g_lv->snap = lv_snapshotCreate();
  s_firstWorldSnapKnown = FALSE;
  g_lv->timeRunning = 0;
  lv_ruleChangesClear();
  lv_serverTickReset();
  lv_presReset();
  lv_turnReset();
  lvRosterClear(&s_roster);
  lvLobbyMapClear(&s_lobbyMap);
  memset(g_lv->kills,        0, sizeof(g_lv->kills));
  memset(g_lv->deaths,       0, sizeof(g_lv->deaths));
  memset(g_lv->gameViewHud,  0, sizeof(g_lv->gameViewHud));
  memset(g_lv->tankInv,      0, sizeof(g_lv->tankInv));

  if (returnValue == TRUE) {
    len = logReadBytes((BYTE *)id, LENGTH_ID);
    if (len != LENGTH_ID || strncmp(id,"WBOLOMOV", LENGTH_ID) != 0) {
      returnValue = FALSE;
    }
  }
  if (returnValue == TRUE) {
    len = logReadBytes(&logVersion, 1);
    if (len <= 0) {
      returnValue = FALSE;
    } else if (logVersion <= LOG_VERSION_V3) {
      /* Every version up to the newest one loads: v0 and v1 XOR'd, v2 and
         v3 plaintext and framed, and the readers below take the version
         the file states rather than assuming the newest. */
      g_lv->loadedLogVersion = logVersion;
    } else {
      returnValue = FALSE;
    }
  }

  if (returnValue == TRUE) {
    returnValue = lv_logReadHeaderMapName();
  }

  if (returnValue == TRUE) {
    logReadBytes(&g_lv->gt, 1);
    logReadBytes(&g_lv->allowHiddenMines, 1);
    logReadBytes(&g_lv->ai, 1);
    { BYTE tmp; logReadBytes(&tmp, 1); g_lv->usePassword = tmp; }
    logReadBytes(&g_lv->maxPlayers, 1);
    logReadBytes(&g_lv->versionMajor, 1);
    logReadBytes(&g_lv->versionMinor, 1);
    logReadBytes(&g_lv->versionRevision, 1);
    logReadBytes(ip, 4);
    snprintf(g_lv->serverIP, sizeof(g_lv->serverIP), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    logReadBytes((BYTE *) &g_lv->serverPort, sizeof(unsigned short));
    g_lv->serverPort = ntohs(g_lv->serverPort);
    logReadBytes((BYTE *) &g_lv->gmeCreateTime, sizeof(int32_t));
    g_lv->gmeCreateTime = ntohl(g_lv->gmeCreateTime);
    len = logReadBytes((BYTE *) &g_lv->wbnKey, 32);
    if (len != 32) {
      returnValue = FALSE;
    }
  }

  /* v2 and later are plaintext: blockKey stays 0 (identity de-XOR). v0/v1
     seed the rolling key from the low byte of the game create time. */
  lv_blocksSetKey(g_lv->loadedLogVersion >= LOG_VERSION_V2
                      ? 0
                      : (BYTE) (g_lv->gmeCreateTime & 0xFF));
  len = logReadBytes(&dataLen, 1);
  if (len != 1 || dataLen != LOG_SNAPSHOT) {
    returnValue = FALSE;
  } else {
    returnValue = lv_processSnapshot();
    /* Latch whether the opening snapshot carried a world, before anything else
     * can decode another one. That is what tells lv_walkLoad whether a
     * lobby ran in front of the event stream. */
    s_openingSnapshotHadWorld = s_lastSnapshotHadWorld;
  }

  g_lv->logLoaded = returnValue;
  return returnValue;
}

/*********************************************************
*NAME:          lv_logLoadFromMemory
*PURPOSE:
*  Loads log data from an in-memory zip buffer.
*  Same as lv_logLoad but uses lv_blocksCreateFromMemory.
*  Takes ownership of zipData.
*********************************************************/
static bool lv_logLoadFromMemory(uint8_t *zipData, size_t zipLen) {
  bool created = lv_blocksCreateFromMemory(zipData, zipLen);

  lv_scriptsLoadFromBlocks();
  lv_ruleChangesClear();
  lv_serverTickReset();
  lv_presReset();
  lv_turnReset();
  if (created != TRUE) {
    g_lv->logLoaded = FALSE;
    return FALSE;
  }
  return lv_logLoadCommon();
}

bool lv_screenLoadMapFromMemoryBegin(uint8_t *zipData, size_t zipLen) {
  lv_screenLoadPrepare();
  return lv_screenLoadStarted(lv_logLoadFromMemory(zipData, zipLen));
}

bool lv_screenLoadMapFromMemory(uint8_t *zipData, size_t zipLen) {
  if (lv_screenLoadMapFromMemoryBegin(zipData, zipLen) == FALSE) {
    return FALSE;
  }
  while (lv_screenLoadStep() > 0) {
  }
  return TRUE;
}

/*********************************************************
*NAME:          lv_screenLoadFromStream
*PURPOSE:
*  Loads the decoder from a plaintext (v2) byte stream. The
*  caller supplies the initial header + opening snapshot bytes
*  here, then appends further records via lv_blocksAppendBytes
*  and steps lv_screenLogTick. Unlike the .wbv zip path there is
*  no fixed total size, so the decompress / total-time /
*  game-info steps are intentionally skipped.
*********************************************************/
bool lv_screenLoadFromStream(const uint8_t *bytes, size_t len) {
  bool ok;

  lv_blocksDestroy();
  lv_screenDestroy();
  lv_screenSetup();
  lv_blocksBeginStream();
  /* A stream has no zip and so no scripts.json: this clears the holder. */
  lv_scriptsLoadFromBlocks();
  lv_ruleChangesClear();
  lv_serverTickReset();
  lv_presReset();
  lv_turnReset();
  if (lv_blocksAppendBytes(bytes, len) != TRUE) {
    g_lv->logLoaded = FALSE;
    lv_rulesRefresh();
    lv_presRebuild(g_lv->timeRunning);
    return FALSE;
  }
  ok = lv_logLoadCommon();
  if (ok == TRUE) {
    /* Publish the header's game information (map name / type / settings) to the
     * front end, as the file and in-memory loaders do — lv_logLoadCommon parses
     * it into g_lv but doesn't push it. This is the spectator seed-load path
     * (lv_specSeedLoad); standalone .wbv loads run through lv_screenLoadMap /
     * lv_screenLoadMapFromMemory and are unaffected. */
    /* The spectator seed's synthesized header carries no real version, so
     * lv_logLoadCommon parsed zeros into g_lv->version*. The spectator runs a
     * protocol compatible with the server, so the client's own build version is
     * the right thing to show — overwrite with it before publishing. The
     * rules do not read this version: a feed takes this build's classic
     * lgm_blast_shape (lv_screenRuleUnsetValue). */
    g_lv->versionMajor    = BOLO_VERSION_MAJOR;
    g_lv->versionMinor    = BOLO_VERSION_MINOR;
    g_lv->versionRevision = BOLO_VERSION_REVISION;
    lv_frontEndSetGameInformation(FALSE, g_lv->versionMajor, g_lv->versionMinor, g_lv->versionRevision, g_lv->mapName, g_lv->gt, g_lv->allowHiddenMines, g_lv->ai, g_lv->gmeStartDelay, g_lv->gmeLength, g_lv->wbnKey, g_lv->gmeCreateTime);
    g_lv->isPlaying = TRUE;
    lv_screenUpdateView(redraw);
    g_lv->state = lv_lr_start;
  }
  /* A feed has no walk: its rules start from scripts.json (none on a stream)
     and the classic values, and its changes arrive as playback meets them. */
  lv_rulesRefresh();
  lv_presRebuild(g_lv->timeRunning);
  return ok;
}

bool lv_screenIsPlaying() {
  return g_lv->isPlaying;
}

/*********************************************************
*NAME:          lv_screenStreamPump
*PURPOSE:
*  Feeds a live, append-only byte stream into the decoder.
*  Appends the caller-supplied newly-arrived bytes, then
*  advances playback over the whole records that are now
*  fully buffered, and parks cleanly when it catches up.
*
*  Appends are record-aligned (the ring and the record
*  translator emit complete records), so logPosition <
*  logSize means at least one complete record is present and
*  one reading tick lands exactly on the next record
*  boundary. When the cursor reaches logSize the decoder is
*  left untouched (state intact, still playing) rather than
*  ticked — a reading tick at the boundary would read a short
*  count and misalign the cursor, and a live stream carries no
*  LOG_QUIT, so "caught up" must never be treated as
*  end-of-log. The isPlaying guard stops the loop if playback
*  ever does finish so a non-advancing tick cannot spin.
*
*  Single-threaded and source-agnostic: the caller supplies
*  the bytes. Returns the decoder's isPlaying state.
*PARAMS:        bytes - newly-arrived stream bytes (may be NULL)
*               len   - number of bytes (may be 0 when caught up)
*RETURNS:       TRUE while playback is live, FALSE once finished.
*********************************************************/
/* --- Spectator live-DVR state (see backend.h / lv_screenSpec* below) --- */
static bool     s_specLiveMode    = false; /* spectatorRun active: append-only pump, host-driven advance */
static bool     s_specFollowLive  = true;  /* TRUE: slam to head; FALSE: parked, paced real-time playback */
static bool     s_specSeekPark    = false; /* a user seek/rewind happened -> park on the next frame update */
static bool     s_specHaveAnchor  = false;
static uint32_t s_specHeadTick    = 0;     /* latest drained forward-record game tick */
static uint32_t s_specAnchorTick  = 0;     /* head tick captured at the last follow-live re-anchor */
static uint32_t s_specAnchorMs    = 0;     /* timeRunning captured at the last follow-live re-anchor */
static uint32_t s_specPaceLastMs  = 0;     /* wall-clock anchor for the parked 20ms pacing accumulator */
static bool     s_specHold        = false; /* an animation of Rewind or Fast Forward moves playback */
static int32_t  s_specPaceAccumMs = 0;

bool lv_screenStreamPump(const uint8_t *bytes, size_t len) {
  if (g_lv == NULL) {
    return FALSE;
  }
  if (bytes != NULL && len > 0) {
    if (lv_blocksAppendBytes(bytes, len) != TRUE) {
      return g_lv->isPlaying;
    }
  }
  /* Live spectator mode appends only — the host advances the decoder itself via
     lv_screenSpecFrameUpdate so a parked view doesn't slam to the head. */
  while (g_lv->isPlaying == TRUE && !s_specLiveMode &&
         lv_logGetCurrentPosition() < lv_logGetTotalSize()) {
    lv_screenLogTick();
  }
  return g_lv->isPlaying;
}

/* Allocate a decoder state, set its field defaults, and register it as the
 * active state. Host-callable: lets a caller drive lv_screenLoadMapFromMemory
 * / lv_screenLogTick / lv_screenCloseLog without the standalone GUI/platform
 * scaffolding. Returns NULL on allocation failure. */
LogViewerState *lv_decoderCreate(bool fromMainMenu) {
  LogViewerState *lv = (LogViewerState *)calloc(1, sizeof(LogViewerState));
  if (lv == NULL) {
    return NULL;
  }
  /* The classic gameplay numbers. calloc gave zeroes, and a zero cap would
     draw every bar empty and divide by zero. */
  lv->rules.tankFullShells = 40;
  lv->rules.tankFullMines  = 40;
  lv->rules.tankFullArmour = 40;
  lv->rules.tankFullTrees  = 40;
  lv->rules.baseFullShells = 90;
  lv->rules.baseFullMines  = 90;
  lv->rules.baseFullArmour = 90;
  lv->rules.pillMaxArmour  = 15;
  lv->rules.tankHitRadius  = 112;   /* TANK_HIT_RADIUS */
  lv->rules.pillRange      = 2048;  /* PILLBOX_RANGE */
  lv->rules.lgmBlastShape  = LGM_BLAST_SHAPE_CLASSIC;
  lv->rules.baseStatusRange = 1792; /* BASE_STATUS_RANGE */

  lv->fromMainMenu = fromMainMenu;
  lv->screenSizeX = MAIN_SCREEN_SIZE_X + 15; /* default 30 */
  lv->screenSizeY = MAIN_SCREEN_SIZE_Y + 15; /* default 30 */
  lv->isLoaded = FALSE;
  lv->isSoundsPlaying = TRUE;
  lv->soundVolume = 50;

  /* Game-view skin state — calloc above already zeroed these, but be
   * explicit so the defaults are visible alongside the other init. */
  lv->gameView = FALSE;
  lv->cameraSlot = 0;
  lv->savedUseTeamColours = FALSE;
  memset(lv->kills, 0, sizeof(lv->kills));
  memset(lv->deaths, 0, sizeof(lv->deaths));
  memset(lv->gameViewHud, 0, sizeof(lv->gameViewHud));
  memset(lv->tankInv, 0, sizeof(lv->tankInv));

  lv_screenSetState(lv);
  /* The same numbers again, from the rules table this time: with no log
     there are no changes and no scripts.json, so every rule is classic. */
  lv_rulesRefresh();
  lv_presRebuild(g_lv->timeRunning);
  return lv;
}

/* Close any loaded log (frees the zip buffer + screen structures), free the
 * decoder state, and clear the active state. NULL-safe. lv_screenCloseLog is
 * safe on a never-loaded state (lv_blocksDestroy and lv_screenDestroy both
 * no-op on the zeroed pointers), so it is called unconditionally. Closing
 * keeps the snapshot list, which a load replaces, so it is freed here. */
void lv_decoderDestroy(LogViewerState *lv) {
  if (lv == NULL) {
    return;
  }
  lv_screenCloseLog();
  lv_snapshotDestroy(&lv->snap);
  free(lv);
  lv_screenSetState(NULL);
}

bool lv_screenCloseLog() {
  /* A load still in progress ends with the log it was opening. */
  s_loadActive = FALSE;
  g_lv->isPlaying = FALSE;
  g_lv->logLoaded = FALSE;
  /* lv_screenRuleValueAt reads the scripts whether or not a log is loaded,
     so the closed recording's are dropped here rather than at the next
     load. */
  memset(&g_lv->scripts, 0, sizeof(g_lv->scripts));
  lv_ruleChangesClear();
  lv_serverTickReset();
  lv_presReset();
  lv_turnReset();
  lv_screenStoreGameSettings(NULL, 0);
  s_gameSettingsWalked = FALSE;

  lv_blocksDestroy();
  lv_screenDestroy();
  return TRUE;
}

void lv_screenSetOffset(BYTE x, BYTE y) {
  g_lv->xOffset = x;
  g_lv->yOffset = y;
  lv_screenClampOffsets();
}
BYTE lv_screenGetOffsetX() {
  return g_lv->xOffset;
}

BYTE lv_screenGetOffsetY() {
  return g_lv->yOffset;
}

BYTE lv_screenGetNumPills() {
  return lv_pillsGetNumPills(&g_lv->pb);
}

BYTE lv_screenGetNumBases() {
  return lv_basesGetNumBases(&g_lv->bs);
}

BYTE lv_screenGetNumStarts() {
  return lv_startsGetNumStarts(&g_lv->ss);
}


bool lv_screenSetStart(BYTE x, BYTE y) {
  BYTE num;
  start s;
  num = lv_startsGetNumStarts(&g_lv->ss);
  if (num >= MAX_STARTS) {
    return FALSE;
  }
  s_sceneLandEdits++;
  lv_basesDeleteBase(&g_lv->bs, x, y);
  lv_startsDeleteStart(&g_lv->ss, x, y);
  lv_pillsDeletePill(&g_lv->pb, x, y);

  lv_mapSetPos(&g_lv->mp, x, y, DEEP_SEA);
  s.x = x;
  s.y = y;
  s.dir = 0;
  num = lv_startsGetNumStarts(&g_lv->ss);
  lv_startsSetNumStarts(&g_lv->ss, (BYTE) (num+1));
  lv_startsSetStart(&g_lv->ss, &s, (BYTE) (num+1));
  return TRUE;
}

bool lv_screenSetPill(BYTE x, BYTE y) {
  BYTE num;
  pillbox s;
  num = lv_pillsGetNumPills(&g_lv->pb);
  if (num >= MAX_PILLS) {
    return FALSE;
  }
  s_sceneLandEdits++;
  lv_basesDeleteBase(&g_lv->bs, x, y);
  lv_startsDeleteStart(&g_lv->ss, x, y);
  lv_pillsDeletePill(&g_lv->pb, x, y);

  lv_mapSetPos(&g_lv->mp, x, y, ROAD);
  s.x = x;
  s.y = y;
  s.owner = 0xFF;
  s.armour = 15;
  s.speed = 0;
  s.inTank = FALSE;
  num = lv_pillsGetNumPills(&g_lv->pb);
  lv_pillsSetNumPills(&g_lv->pb, (BYTE) (num+1));
  lv_pillsSetPill(&g_lv->pb, &s, (BYTE) (num+1));
  return TRUE;

}

bool lv_screenSetBase(BYTE x, BYTE y) {
  BYTE num;
  base s;

  num = lv_basesGetNumBases(&g_lv->bs);
  if (num >= MAX_BASES) {
    return FALSE;
  }
  s_sceneLandEdits++;
  lv_basesDeleteBase(&g_lv->bs, x, y);
  lv_startsDeleteStart(&g_lv->ss, x, y);
  lv_pillsDeletePill(&g_lv->pb, x, y);

  lv_mapSetPos(&g_lv->mp, x, y, ROAD);
  s.x = x;
  s.y = y;
  s.owner = 0xFF;
  s.armour = 90;
  s.mines = 90;
  s.shells = 90;


  num = lv_basesGetNumBases(&g_lv->bs);
  lv_basesSetNumBases(&g_lv->bs, (BYTE) (num+1));
  lv_basesSetBase(&g_lv->bs, &s, (BYTE) (num+1));
  return TRUE;
}

/*********************************************************
*NAME:          lv_screenIsMine
*AUTHOR:        John Morrison
*CREATION DATE: 6/11/98
*LAST MODIFIED: 6/11/98
*PURPOSE:
*  Returns if a square on the screen should have a mine
*  drawn on it.
*  If value is out of range returns FALSE
*
*ARGUMENTS:
*  value  - Pointer to the screenMines structure
*  xValue - The X co-ordinate
*  yValue - The Y co-ordinate
*********************************************************/
bool lv_screenIsMine(screenMines *value,BYTE xValue, BYTE yValue) {
  bool returnValue = FALSE; /* Value to return */

  /* Same +1 margin geometry as the screen tile buffer; see lv_screenGetPos. */
  if (xValue <= lv_screenGetSizeX() && yValue <= lv_screenGetSizeY()) {
    returnValue = *((*value)->mineItem+(yValue*(lv_screenGetSizeX()+1)+xValue));
  }
  return returnValue;
}

/*********************************************************
*NAME:          lv_screenNumPills
*AUTHOR:        John Morrison
*CREATION DATE: 21/12/98
*LAST MODIFIED: 21/12/98
*PURPOSE:
*  Returns the number of pillboxes
*
*ARGUMENTS:
*
*********************************************************/
BYTE lv_screenNumPills(void) {
  return lv_pillsGetNumPills(&g_lv->pb);
}

/*********************************************************
*NAME:          lv_screenNumBases
*AUTHOR:        John Morrison
*CREATION DATE: 21/12/98
*LAST MODIFIED: 21/12/98
*PURPOSE:
*  Returns the number of bases
*
*ARGUMENTS:
*
*********************************************************/
BYTE lv_screenNumBases(void) {
  return lv_basesGetNumBases(&g_lv->bs);
}


BYTE lv_screenGetSizeX() {
  return g_lv->screenSizeX;
}

BYTE lv_screenGetSizeY() {
  return g_lv->screenSizeY;
}

/* Forward declaration for draw.c function */
extern void lv_drawResizeRenderTarget(void);

void lv_screenSetSizeX(BYTE x) {
  g_lv->screenSizeX = x;
  if (g_lv->view != NULL) {
    BYTE *newItems = malloc((lv_screenGetSizeX()+2) * (lv_screenGetSizeY()+2));
    if (newItems != NULL) {
      free((*g_lv->view).screenItem);
      (*g_lv->view).screenItem = newItems;
    }
  }
  if (g_lv->mineView != NULL) {
    bool *newItems = malloc((lv_screenGetSizeX()+1) * (lv_screenGetSizeY()+1) * sizeof(bool));
    if (newItems != NULL) {
      free((*g_lv->mineView).mineItem);
      (*g_lv->mineView).mineItem = newItems;
    }
  }
  /* A wider grid shrinks the range the offset may sit in. */
  lv_screenClampOffsets();
  /* Resize the render target to match the new screen size.
   * This is critical for correct mouse coordinate mapping. */
  lv_drawResizeRenderTarget();
}

void lv_screenSetSizeY(BYTE y) {
  g_lv->screenSizeY = y;
  if (g_lv->view != NULL) {
    BYTE *newItems = malloc((lv_screenGetSizeX()+2) * (lv_screenGetSizeY()+2));
    if (newItems != NULL) {
      free((*g_lv->view).screenItem);
      (*g_lv->view).screenItem = newItems;
    }
  }
  if (g_lv->mineView != NULL) {
    bool *newItems = malloc((lv_screenGetSizeX()+1) * (lv_screenGetSizeY()+1) * sizeof(bool));
    if (newItems != NULL) {
      free((*g_lv->mineView).mineItem);
      (*g_lv->mineView).mineItem = newItems;
    }
  }
  /* A taller grid shrinks the range the offset may sit in. */
  lv_screenClampOffsets();
  /* Resize the render target to match the new screen size.
   * This is critical for correct mouse coordinate mapping. */
  lv_drawResizeRenderTarget();
}

void lv_screenGetOffsets(BYTE *x, BYTE *y) {
  if (x != NULL) {
    *x = g_lv->xOffset;
  }
  if (y != NULL) {
    *y = g_lv->yOffset;
  }
}

/* The part of the view under a clear sidebar at each edge (backend.h). */
static int s_viewInsetL = 0, s_viewInsetT = 0, s_viewInsetR = 0, s_viewInsetB = 0;

void lv_screenSetViewInset(int left, int top, int right, int bottom) {
  s_viewInsetL = (left > 0) ? left : 0;
  s_viewInsetT = (top > 0) ? top : 0;
  s_viewInsetR = (right > 0) ? right : 0;
  s_viewInsetB = (bottom > 0) ? bottom : 0;
}

void lv_screenGetViewInset(int *left, int *top, int *right, int *bottom) {
  if (left != NULL) *left = s_viewInsetL;
  if (top != NULL) *top = s_viewInsetT;
  if (right != NULL) *right = s_viewInsetR;
  if (bottom != NULL) *bottom = s_viewInsetB;
}

/* The middle of the visible map from the start of the view, in pixels and
 * in whole squares. Half the view when no sidebar is clear. */
static int lvViewCentrePxX(void) {
  return lvDockClearViewCentre(lv_screenGetSizeX() * TILE_SIZE_X, s_viewInsetL, s_viewInsetR);
}

static int lvViewCentrePxY(void) {
  return lvDockClearViewCentre(lv_screenGetSizeY() * TILE_SIZE_Y, s_viewInsetT, s_viewInsetB);
}

void lv_screenGetSubOffset(int *x, int *y) {
  if (x != NULL) *x = g_lv->subPxX;
  if (y != NULL) *y = g_lv->subPxY;
}

void lv_screenSetSubOffset(int x, int y) {
  g_lv->subPxX = x;
  g_lv->subPxY = y;
}

/* Decompose a total pan position (in zoom-1 native pixels) into
 * (xOffset,yOffset) tile + (subPxX,subPxY) pixel components, clamping
 * to the map. The whole-tile range matches the existing resize-time
 * clamp ([0, 255 - screenSize]); when the viewport reaches that edge
 * we force sub-pixel to zero so the trailing edge has no bleed past
 * the rendered tiles. */
void lv_screenPanToTotalPixels(int totalPxX, int totalPxY) {
  if (g_lv->logLoaded == FALSE) {
    return;
  }

  int sizeX = lv_screenGetSizeX();
  int sizeY = lv_screenGetSizeY();
  int maxOffX = 255 - sizeX; if (maxOffX < 0) maxOffX = 0;
  int maxOffY = 255 - sizeY; if (maxOffY < 0) maxOffY = 0;
  int maxPxX = maxOffX * TILE_SIZE_X;
  int maxPxY = maxOffY * TILE_SIZE_Y;

  if (totalPxX < 0) totalPxX = 0;
  if (totalPxY < 0) totalPxY = 0;
  if (totalPxX > maxPxX) totalPxX = maxPxX;
  if (totalPxY > maxPxY) totalPxY = maxPxY;

  int newOffX = totalPxX / TILE_SIZE_X;
  int newOffY = totalPxY / TILE_SIZE_Y;
  int newSubX = totalPxX - newOffX * TILE_SIZE_X;
  int newSubY = totalPxY - newOffY * TILE_SIZE_Y;

  bool wholeChanged = ((BYTE)newOffX != g_lv->xOffset) ||
                      ((BYTE)newOffY != g_lv->yOffset);
  bool subChanged   = (newSubX != g_lv->subPxX) || (newSubY != g_lv->subPxY);

  g_lv->subPxX = newSubX;
  g_lv->subPxY = newSubY;

  if (wholeChanged) {
    g_lv->xOffset = (BYTE)newOffX;
    g_lv->yOffset = (BYTE)newOffY;
  }

  /* Mutate the camera ONLY — never render here. Both hosts consume
   * wantScreenUpdate at the top of their next frame (lvEmbedFrameTexture for
   * the embedded reel, the logviewer.c main loop for the standalone app), and
   * that is the only place a render pairs coherently with the blit-offset
   * snapshot. Pan input runs AFTER the frame's image was already recorded, so
   * an inline lv_screenUpdate(redraw) on a whole-tile crossing repainted the
   * texture for the NEW camera while the frame presented it with the OLD
   * offsets — one displaced frame at every tile boundary of a drag, the
   * reel's "flickers every ~16 pixels of pan". Deferring to the flag renders
   * once, next frame, with matched offsets. Cheap: the redraw is
   * differential, so an unchanged grid blits nothing. */
  if (wholeChanged || subChanged) {
    g_lv->wantScreenUpdate = TRUE;
    /* The view has been put somewhere: the first view of the log is over. */
    lv_screenFirstViewCancel();
  }
}

/* The teams of the players the next line is about (lv_messageTagPlayers),
 * -1 for none. lv_messageAddAt clears them once the line is added. */
static int s_eventTeam = -1;
static int s_eventOtherTeam = -1;
/* The first of those players, 0..15, or -1. Cleared with the teams. */
static int s_eventPlayer = -1;
/* The kind of ping the next line is (lv_messageTagPing), -1 for a line that
 * is not a ping. Cleared with the teams. */
static int s_eventPing = -1;
/* The parts of the next line when it is a chat line (lv_messageTagChat), for
 * the Chat panel. s_eventChat is false for any other line. Cleared with the
 * teams. */
static bool s_eventChat = false;
/* The size in ms of the server overrun the next line reports
 * (lv_messageTagOverrun), 0 for a line that is not one. Cleared with the
 * teams. */
static int s_eventOverrunMs = 0;
static char s_eventChatFrom[256];
static char s_eventChatNote[256];
static bool s_eventChatHasNote = false;
static char s_eventChatText[256];

/* The team a player is in as the line is added, 0..15, or -1. The team is
 * kept, not the player: the player can change team later in the log, and
 * the line is about the team it was in then. */
static int lv_screenEventTeamOf(int player) {
  BYTE team;
  if (player < 0 || player >= MAX_TANKS) return -1;
  team = lv_playersGetTeamForOwner((BYTE) player);
  return (team < NEUTRAL_TEAM) ? (int) team : -1;
}

void lv_messageTagPlayers(int actor, int other) {
  s_eventPlayer = (actor >= 0 && actor < MAX_TANKS) ? actor : -1;
  s_eventTeam = lv_screenEventTeamOf(actor);
  s_eventOtherTeam = lv_screenEventTeamOf(other);
}

void lv_messageTagPing(int pingKind) {
  s_eventPing = (pingKind >= 0) ? pingKind : -1;
}

void lv_messageTagChat(const char *from, const char *note, const char *text) {
  s_eventChat = true;
  snprintf(s_eventChatFrom, sizeof(s_eventChatFrom), "%s", from ? from : "");
  s_eventChatHasNote = (note != NULL && note[0] != '\0');
  snprintf(s_eventChatNote, sizeof(s_eventChatNote), "%s",
           s_eventChatHasNote ? note : "");
  snprintf(s_eventChatText, sizeof(s_eventChatText), "%s", text ? text : "");
}

int lv_screenEventChat(const char **from, const char **note, const char **text) {
  if (!s_eventChat) return 0;
  if (from != NULL) *from = s_eventChatFrom;
  if (note != NULL) *note = s_eventChatHasNote ? s_eventChatNote : NULL;
  if (text != NULL) *text = s_eventChatText;
  return 1;
}

int lv_screenEventPing(void) { return s_eventPing; }

void lv_messageTagOverrun(int sizeMs) {
  s_eventOverrunMs = (sizeMs > 0) ? sizeMs : 0;
}

int lv_screenEventOverrunMs(void) { return s_eventOverrunMs; }

int lv_screenEventPlayer(void) { return s_eventPlayer; }

void lv_screenEventTeams(int *team, int *otherTeam) {
  if (team != NULL) *team = s_eventTeam;
  if (otherTeam != NULL) *otherTeam = s_eventOtherTeam;
}

/* lv_team_colour.h counts the teams and the places of tc[] by number. */
typedef char lvTeamColourCountCheck[(LV_TEAM_COLOUR_TEAMS == MAX_TANKS &&
                                     LV_TEAM_COLOUR_NEUTRAL == NEUTRAL_TEAM &&
                                     sizeof(((LogViewerState *) 0)->tc) ==
                                         LV_TEAM_COLOUR_SLOTS) ? 1 : -1];

/* The palette entry a team is drawn in: the one the Team Colours dialog has
   for it (lv_team_colour.h). A number that is not a team gives the dialog's
   Neutral entry. This is the one place that reads tc[] for drawing; the map,
   the simplified view and every panel get a team's colour from here, so a
   change in the dialog shows everywhere on the next frame. */
unsigned char lv_screenTeamColour(int team) {
  if (g_lv == NULL) return 0;
  return lvTeamColourEntry(g_lv->tc, team);
}

/* The palette entry neutral pillboxes are drawn in, or -1 for the game's
   red tile: the Team Colours dialog's Neutral entry, whatever colours the
   teams have. It is -1 when the map does not draw team colours (switched
   off, or a player's perspective on), as the map then shows the game's own
   red tile. The map, the HUD and every panel ask here, so a neutral
   pillbox is one colour everywhere. */
int lv_screenNeutralPillEntry(void) {
  if (g_lv == NULL || !g_lv->useTeamColours || lv_playersHasPerspective()) {
    return -1;
  }
  return (int) lv_screenTeamColour(NEUTRAL_TEAM);
}

void lv_messageAdd(lvEventKind kind, messageType msgType, langid topId,
                   langid bodyId, const MessageArgs *args) {
  lv_messageAddAt(kind, 0, 0, msgType, topId, bodyId, args);
}

/* Give a rendered line to the text dump, or else to the host's events
 * panel, with the tags set for it, and clear the tags. FALSE when the text
 * dump took it. */
static bool lv_messageHandOver(lvEventKind kind, int mapX, int mapY,
                               const char *body) {
  bool host = (s_observer == NULL);
  /* Cell (0,0) is the decoder's "not on the map", never a real place. */
  if (mapX <= 0 && mapY <= 0) {
    mapX = -1;
    mapY = -1;
  }
  if (!host) {
    /* The text dump takes the line and the host sees none of it. */
    if (s_observer->event != NULL) {
      s_observer->event(s_observer->ctx, (int)kind, mapX, mapY, body);
    }
  } else {
    /* The host takes the tags with the line (lv_screenEventTeams,
       lv_screenEventPing, lv_screenEventChat, lv_screenEventOverrunMs). */
    lv_windowAddEvent(0, (int)kind, mapX, mapY, (char *)body);
  }
  s_eventTeam = -1;
  s_eventOtherTeam = -1;
  s_eventPing = -1;
  s_eventPlayer = -1;
  s_eventChat = false;
  s_eventOverrunMs = 0;
  return host;
}

void lv_messageAddText(lvEventKind kind, const char *text) {
  (void)lv_messageHandOver(kind, -1, -1, text != NULL ? text : "");
}

/* The source of the last line the newswire was fed, for the header blanking
 * below; -1 for none yet. */
static int s_newswireLastSource = -1;

void lv_screenNewswireRestart(void) {
  s_newswireLastSource = -1;
}

void lv_messageAddAt(lvEventKind kind, int mapX, int mapY,
                     messageType msgType, langid topId, langid bodyId,
                     const MessageArgs *args) {
  /* The events panel renders a single line per message — the channel
   * header (topId) is not displayed. Render the body via the lang
   * runtime so each viewer sees its own language; switching languages
   * mid-replay does not retranslate prior entries, because the
   * events panel stores rendered strings. */
  char body[FILENAME_MAX];
  const char *rendered = langGetTextFmt(bodyId, args);
  body[0] = '\0';
  if (rendered) {
    snprintf(body, sizeof(body), "%s", rendered);
  }
  if (!lv_messageHandOver(kind, mapX, mapY, body)) {
    return;
  }

  /* The text dump and the load decode the whole log once. The marquee queue
   * is walked to its tail on every append, so feeding it a whole round here
   * would cost the square of its length, for text the seek back to the
   * start throws away. */
  if (s_eventScan || s_scanGathers) {
    return;
  }

  /* Feed the scrolling-marquee queue used by the trailer game view.
   * Mirror the live game's clientMessageAdd: the channel header
   * (topId — e.g. "Newswire:") goes on the top line on the first
   * message of a run from a given source, and is blanked on
   * consecutive messages of the same source so successive entries
   * read as one continuing transcript. The queue is dormant when
   * the game view isn't running (no consumer); the cost is one
   * list-append per event. */
  {
    const char *topRendered =
        (s_newswireLastSource != (int)msgType) ? langGetText(topId) : MESSAGE_EMPTY;
    s_newswireLastSource = (int)msgType;
    char top[FILENAME_MAX];
    top[0] = '\0';
    if (topRendered) {
      snprintf(top, sizeof(top), "%s", topRendered);
    }
    lv_messageAddItem(top, body);
  }
}

/* Format an absolute log time as the displayed (window-relative) time, to the
   hundredth of a second: "19:48.22", and "1:02:07.22" from one hour on
   (lv_time_fmt.h). The time is the tick's own, cut to hundredths, never
   rounded to the second first. */
void lv_screenFormatTime(uint32_t absMs, char *dest, size_t destSize) {
  uint32_t start = lv_windowStartMs();
  lvTimeFormat((absMs > start) ? (absMs - start) : 0u, 1, dest, destSize);
}

/* The playback time to the second ("19:48"), for the name of a saved map.
   dest holds LV_TIME_TEXT_MAX characters or more. */
void lv_screenGetTime(char *dest) {
  uint32_t start = lv_windowStartMs();
  uint32_t now   = g_lv->timeRunning;
  lvTimeFormat((now > start) ? (now - start) : 0u, 0, dest, LV_TIME_TEXT_MAX);
}


void lv_screenMouseCentreClick(int xPos, int yPos) {
  div_t dt;        /* Used for integer division */
  int xClick;
  int yClick;
  int cx, cy;

  if (g_lv->logLoaded == FALSE) {
    return;
  }
  dt = div(xPos, (16)); //screenSizeX
  xClick = (int) (dt.quot);
  dt = div(yPos, (16)); //screenSizeY
  yClick = (int) (dt.quot);
  /* In int, then clamped: the BYTE arithmetic this used to do wrapped a click
   * near the top-left to the far side of the map, and a click near the
   * bottom-right past column 255. */
  cx = ((int)g_lv->xOffset + xClick) - lvViewCentrePxX() / TILE_SIZE_X;
  cy = ((int)g_lv->yOffset + yClick) - lvViewCentrePxY() / TILE_SIZE_Y;
  if (cx < 0) cx = 0;
  if (cy < 0) cy = 0;
  if (cx > 255) cx = 255;
  if (cy > 255) cy = 255;
  g_lv->xOffset = (BYTE)cx;
  g_lv->yOffset = (BYTE)cy;
  lv_screenClampOffsets();
  lv_screenFirstViewCancel();
  /* Defer to the flag — see lv_screenPanToTotalPixels. */
  g_lv->wantScreenUpdate = TRUE;
}

/* Centre the game view on a map cell, clamped so the view stays on the map
 * (xOffset/yOffset are unsigned tile indices, and the right and bottom edges
 * must not pass 255 or the view wraps). A jump to a cell is a whole-tile
 * move, so a partial drag in flight is dropped, as the zoom does. */
void lv_screenCentreOnCell(int mapX, int mapY) {
  int cx, cy;
  if (g_lv->logLoaded == FALSE) {
    return;
  }
  cx = mapX - lvViewCentrePxX() / TILE_SIZE_X;
  cy = mapY - lvViewCentrePxY() / TILE_SIZE_Y;
  if (cx < 0) cx = 0;
  if (cy < 0) cy = 0;
  if (cx > 255) cx = 255;
  if (cy > 255) cy = 255;
  g_lv->xOffset = (BYTE)cx;
  g_lv->yOffset = (BYTE)cy;
  g_lv->subPxX = 0;
  g_lv->subPxY = 0;
  lv_screenClampOffsets();
  lv_screenFirstViewCancel();
  /* Defer to the flag — see lv_screenPanToTotalPixels. */
  g_lv->wantScreenUpdate = TRUE;
}

/* Put a map cell in the middle of the visible map area, for a jump to an
 * event there. viewPtsW and viewPtsH are the size of that area in points:
 * the window less the menu bar and the sidebars, which is where the map
 * shows; zoom is the map's zoom. A size of 0 or less stands for the whole
 * grid (a host with no sidebars). The middle of the cell goes to the middle
 * of the area, to the pixel (lvFlashCentreScroll); near an edge of the map
 * it goes as near as the map allows.
 *
 * With "Tank Centred" on, and in the game view, the view belongs to the
 * followed tank and is not moved at all: the ring's host then points to a
 * place the view does not show with an arrow at its edge. Returns 1 when the
 * view is the user's and was placed. */
int lv_screenShowCell(int mapX, int mapY, float viewPtsW, float viewPtsH, float zoom) {
  int sizeX, sizeY, maxOffX, maxOffY;
  float mapPxW, mapPxH;

  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return 0;
  }
  if (g_lv->centredTank == TRUE) {
    return 0;
  }
  /* The game view's camera is the followed tank's (lvFlashCameraFollowsTank):
     the host puts it back on that tank after the jump. */
  if (lvFlashCameraFollowsTank(g_lv->gameView ? 1 : 0)) {
    return 0;
  }
  sizeX = lv_screenGetSizeX();
  sizeY = lv_screenGetSizeY();
  if (zoom <= 0.0f) zoom = 1.0f;
  mapPxW = (viewPtsW > 0.0f) ? viewPtsW / zoom : (float)(sizeX * TILE_SIZE_X);
  mapPxH = (viewPtsH > 0.0f) ? viewPtsH / zoom : (float)(sizeY * TILE_SIZE_Y);
  /* The view starts under a clear left or top sidebar, and the visible area
     after it: its middle is that much further from the view's start. */
  mapPxW += 2.0f * (float)s_viewInsetL;
  mapPxH += 2.0f * (float)s_viewInsetT;
  /* The same limits lv_screenPanToTotalPixels keeps. */
  maxOffX = 255 - sizeX; if (maxOffX < 0) maxOffX = 0;
  maxOffY = 255 - sizeY; if (maxOffY < 0) maxOffY = 0;
  lv_screenPanToTotalPixels(
      lvFlashCentreScroll(mapX, mapPxW, TILE_SIZE_X, maxOffX * TILE_SIZE_X),
      lvFlashCentreScroll(mapY, mapPxH, TILE_SIZE_Y, maxOffY * TILE_SIZE_Y));
  lv_screenFirstViewCancel();
  g_lv->wantScreenUpdate = TRUE;
  return 1;
}

/* Put a map pixel (zoom 1, TILE_SIZE to a square) in the middle of a part of
 * the view, to the pixel (lvViewCentreScrollPx). The part is given from the
 * view's own start, in points: where it starts and how long it is, each way.
 * zoom is the map's zoom. Near an edge of the map the place goes as near the
 * middle as the map allows.
 *
 * Unlike lv_screenShowCell this does not ask about "Tank Centred": the caller
 * has turned it off, or the view is about to follow the tank again. In the
 * game view the camera is the followed tank's and nothing moves. Returns 1
 * when the view was placed. */
int lv_screenCentrePxIn(float mapPxX, float mapPxY, float startPtX, float startPtY,
                        float lenPtX, float lenPtY, float zoom) {
  int maxOffX, maxOffY;

  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return 0;
  }
  if (lvFlashCameraFollowsTank(g_lv->gameView ? 1 : 0)) {
    return 0;
  }
  /* The same limits lv_screenPanToTotalPixels keeps. */
  maxOffX = 255 - lv_screenGetSizeX(); if (maxOffX < 0) maxOffX = 0;
  maxOffY = 255 - lv_screenGetSizeY(); if (maxOffY < 0) maxOffY = 0;
  lv_screenPanToTotalPixels(
      lvViewCentreScrollPx(mapPxX, startPtX, lenPtX, zoom, maxOffX * TILE_SIZE_X),
      lvViewCentreScrollPx(mapPxY, startPtY, lenPtY, zoom, maxOffY * TILE_SIZE_Y));
  lv_screenFirstViewCancel();
  g_lv->wantScreenUpdate = TRUE;
  return 1;
}

/* The same for the middle of a map cell. */
int lv_screenCentreCellIn(int mapX, int mapY, float startPtX, float startPtY,
                          float lenPtX, float lenPtY, float zoom) {
  return lv_screenCentrePxIn(((float)mapX + 0.5f) * (float)TILE_SIZE_X,
                             ((float)mapY + 0.5f) * (float)TILE_SIZE_Y,
                             startPtX, startPtY, lenPtX, lenPtY, zoom);
}

/* Counts the seeks: every request to move playback other than by playing.
 * What is tied to one jump (the ring round an event's place) keeps the count
 * it started at and ends when the count has moved on. */
static uint32_t s_seekSerial = 0;

uint32_t lv_screenSeekSerial(void) { return s_seekSerial; }

/* Takes an absolute log time (highlight clip times are absolute) and clamps it
 * into the presented window. */
void lv_screenSeekToTimeMs(uint32_t ms) {
  uint32_t start = lv_windowStartMs();
  uint32_t len   = lv_windowLenMs();
  if (len == 0) return;
  if (ms < start) ms = start;
  if (ms > start + len) ms = start + len;
  lv_screenSeekToAbsoluteMs(ms);
}

/* Send the selected item's details to the Item Information panel. Not while
   fast forwarding: the panel is not kept up to date then, and the next
   ordinary step fills it in. */
static void screenShowSelectedItem(void) {
  if (g_lv->fastForwarding == FALSE) {
    if (g_lv->selectedItemType == 0) {
      lv_updateItem(0, 0, 0, 0, 0, 0, 0, 0, 0);
    } else if (g_lv->selectedItemType == 1) {
      lv_updateItem(1, g_lv->selectedItem, g_lv->bs->item[g_lv->selectedItem].owner, g_lv->bs->item[g_lv->selectedItem].x, g_lv->bs->item[g_lv->selectedItem].y, g_lv->bs->item[g_lv->selectedItem].armour, g_lv->bs->item[g_lv->selectedItem].shells, g_lv->bs->item[g_lv->selectedItem].mines, FALSE);
    } else {
      lv_updateItem(2, g_lv->selectedItem, g_lv->pb->item[g_lv->selectedItem].owner, g_lv->pb->item[g_lv->selectedItem].x, g_lv->pb->item[g_lv->selectedItem].y, g_lv->pb->item[g_lv->selectedItem].armour, 0, 0, g_lv->pb->item[g_lv->selectedItem].inTank);
    }
  }
}

void lv_screenMouseInformationClick(int xPos, int yPos) {
  div_t dt;        /* Used for integer division */
  int xClick;
  int yClick;
  BYTE mapX, mapY;  /* Map coordinates */

  if (g_lv->logLoaded == FALSE) {
    return;
  }

  dt = div(xPos, (16)); //screenSizeX
  xClick = (int) (dt.quot);
  dt = div(yPos, (16)); //screenSizeY
  yClick = (int) (dt.quot);

  /* Calculate map coordinates */
  mapX = (BYTE) (g_lv->xOffset + xClick);
  mapY = (BYTE) (g_lv->yOffset + yClick);

  // Item info
  if (lv_pillsExistPos(&g_lv->pb, mapX, mapY) == TRUE) {
    g_lv->selectedItem = lv_pillsItemNumAt(&g_lv->pb, mapX, mapY);
    g_lv->selectedItemType = 2;
  } else if (lv_basesExistPos(&g_lv->bs, mapX, mapY) == TRUE) {
    g_lv->selectedItem = lv_basesItemNumAt(&g_lv->bs, mapX, mapY);
    g_lv->selectedItemType = 1;
  }


  screenShowSelectedItem();
}

/* Select a pillbox or a base by its number, as a click on it on the map does.
   For the HUD panel, where the icon clicked on names the item outright.
   itemType is 1 for a base and 2 for a pillbox; itemNum counts from 0. An
   item the log does not have, or one it has taken off the map, changes
   nothing. The caller holds the client mutex: the decoder writes the same
   stores. */
void lv_screenSelectItem(BYTE itemType, BYTE itemNum) {
  if (g_lv->logLoaded == FALSE) {
    return;
  }
  if (itemType == 1) {
    if (g_lv->bs == NULL || itemNum >= lv_basesGetNumBases(&g_lv->bs) ||
        lv_basesIsActive(&g_lv->bs, (BYTE) (itemNum + 1)) == FALSE) {
      return;
    }
  } else if (itemType == 2) {
    if (g_lv->pb == NULL || itemNum >= lv_pillsGetNumPills(&g_lv->pb) ||
        lv_pillsIsActive(&g_lv->pb, (BYTE) (itemNum + 1)) == FALSE) {
      return;
    }
  } else {
    return;
  }
  g_lv->selectedItem = itemNum;
  g_lv->selectedItemType = itemType;
  screenShowSelectedItem();
}

/* Show the game as one player sees it: the HUD panel draws the game's own
   icons for that player and the map its own / allied / hostile colours. The
   perspective is the viewer's "self" player (lv_players.h) with a mark that
   says it was picked on purpose. A second pick of the same player turns it
   off. A slot with no player in it changes nothing. The caller holds the
   client mutex. */
void lv_screenTogglePerspective(BYTE playerNum) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE ||
      lv_playersIsInUse(playerNum) == FALSE) {
    return;
  }
  if (lv_playersHasPerspective() == TRUE && lv_playersGetSelf() == playerNum) {
    lv_playersClearPerspective();
  } else {
    lv_playersSetPerspective(playerNum);
  }
  g_lv->wantScreenUpdate = TRUE;
}

/* The slot of the player whose view is shown, or -1 for the view of all
   teams. The caller holds the client mutex. */
int lv_screenPerspectivePlayer(void) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE ||
      lv_playersHasPerspective() == FALSE) {
    return -1;
  }
  return (int) lv_playersGetSelf();
}

/* Back to all teams. The caller holds the client mutex and marks the map for
   a redraw. */
void lv_screenClearPerspective(void) {
  if (g_lv == NULL || lv_playersHasPerspective() == FALSE) {
    return;
  }
  lv_playersClearPerspective();
  g_lv->wantScreenUpdate = TRUE;
}

/* Turn the perspective off when its player is gone: the player left, or
   another one has the slot now. Returns TRUE when it did, and the map then
   needs a redraw. This is asked once a frame and not as the decoder runs: a
   seek and the scan at load play through times when the player is not there
   yet. The caller holds the client mutex. */
bool lv_screenCheckPerspective(void) {
  if (g_lv == NULL || lv_playersCheckPerspective() == FALSE) {
    return FALSE;
  }
  g_lv->wantScreenUpdate = TRUE;
  return TRUE;
}

/* What a thing owned by player `owner` is to the perspective player. */
static LvHudRelation screenHudRelation(bool perspective, BYTE viewer,
                                       bool hasOwner, BYTE owner) {
  if (perspective == FALSE) {
    return LV_HUD_REL_NONE;
  }
  return lvHudRelation(hasOwner != FALSE, owner == viewer,
                       hasOwner != FALSE && owner != viewer &&
                           lv_playersIsAllie(owner, viewer) == TRUE);
}

/* The chip the panels draw in front of the name of the player in a slot
   (LvBotChip): none for a person and for a slot nobody is in. The green chip
   is for the perspective player and its allies, as the game draws a bot on
   the player's side; any other bot has the red chip. The caller holds the
   client mutex. */
int lv_screenBotChip(BYTE slot) {
  bool perspective;
  BYTE viewer;

  if (g_lv == NULL || slot >= MAX_TANKS || lv_playersIsInUse(slot) == FALSE) {
    return LV_BOT_CHIP_NONE;
  }
  perspective = lv_playersHasPerspective();
  viewer = lv_playersGetSelf();
  return (int) lvBotChipFor(lv_playersIsBot(slot) != FALSE, perspective != FALSE,
      slot == viewer,
      perspective != FALSE && slot != viewer && lv_playersIsAllie(slot, viewer) == TRUE);
}

/* Copy out what the HUD panel draws: for each tank, pillbox and base slot
   the icon it shows, who owns it and the colour of the owner's team, and
   with a perspective on what it is to that player. With no log loaded every
   slot is empty. The caller holds the client mutex. */
void lv_screenHudSnapshot(LvHudSnapshot *out) {
  BYTE count;
  BYTE total;
  bool perspective;
  BYTE viewer;

  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return;
  }

  perspective = lv_playersHasPerspective();
  viewer = lv_playersGetSelf();
  /* The colour of a neutral pillbox, as the map draws it this frame. */
  out->neutralPill = (signed char) lv_screenNeutralPillEntry();
  {
    int sel = lv_screenSelectedTank();
    if (sel >= 0) {
      out->hasSelected = 1;
      out->selected = (unsigned char) sel;
    }
  }
  if (perspective == TRUE) {
    out->perspective = 1;
    out->viewer = viewer;
    lv_screenGetPlayerName(out->viewerName, viewer, sizeof(out->viewerName));
    out->viewerChip = (unsigned char) lv_screenBotChip(viewer);
  }

  for (count = 0; count < MAX_TANKS && count < LV_HUD_SLOTS; count++) {
    LvHudSlot *slot = &out->tanks[count];
    slot->icon = (unsigned char) lvHudTankIcon(lv_playersIsInUse(count) == TRUE);
    slot->owner = count;
    slot->team = lv_playersGetTeamForOwner(count);
    slot->hasTeam = (slot->team != NEUTRAL_TEAM);
    slot->colour = lv_screenTeamColour(slot->team);
    slot->relation = (unsigned char) screenHudRelation(perspective, viewer,
        slot->icon != LV_HUD_ICON_EMPTY, count);
    slot->chip = (unsigned char) lv_screenBotChip(count);
  }

  total = (g_lv->pb != NULL) ? lv_pillsGetNumPills(&g_lv->pb) : 0;
  for (count = 0; count < total && count < LV_HUD_SLOTS; count++) {
    LvHudSlot *slot = &out->pills[count];
    const pillbox *p = &g_lv->pb->item[count];
    slot->icon = (unsigned char) lvHudPillIcon(
        lv_pillsIsActive(&g_lv->pb, (BYTE) (count + 1)) != FALSE,
        p->owner == NEUTRAL, p->armour, p->inTank != FALSE);
    slot->owner = p->owner;
    slot->team = lv_playersGetTeamForOwner(p->owner);
    slot->hasTeam = (slot->team != NEUTRAL_TEAM);
    slot->colour = lv_screenTeamColour(slot->team);
    slot->relation = (unsigned char) screenHudRelation(perspective, viewer,
        p->owner != NEUTRAL, p->owner);
  }

  total = (g_lv->bs != NULL) ? lv_basesGetNumBases(&g_lv->bs) : 0;
  for (count = 0; count < total && count < LV_HUD_SLOTS; count++) {
    LvHudSlot *slot = &out->bases[count];
    const base *b = &g_lv->bs->item[count];
    slot->icon = (unsigned char) lvHudBaseIcon(
        lv_basesIsActive(&g_lv->bs, (BYTE) (count + 1)) != FALSE,
        b->owner == NEUTRAL, b->armour);
    slot->owner = b->owner;
    slot->team = lv_playersGetTeamForOwner(b->owner);
    slot->hasTeam = (slot->team != NEUTRAL_TEAM);
    slot->colour = lv_screenTeamColour(slot->team);
    slot->relation = (unsigned char) screenHudRelation(perspective, viewer,
        b->owner != NEUTRAL, b->owner);
  }
}

/* Copy out what the Overview panel shows: for each team in the game the
   pillboxes and bases it owns now, with the ones nobody owns and the totals.
   It is read off the pillboxes and bases as they are at the playback time,
   so it is right after a seek either way. A pillbox carried in a tank is its
   owner's; one whose owner has left the game is counted as neutral. With no
   log loaded the table is empty. The caller holds the client mutex. */
void lv_screenOverviewSnapshot(LvOverview *out) {
  BYTE count;
  BYTE total;

  if (out == NULL) {
    return;
  }
  lvOverviewInit(out);
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return;
  }

  for (count = 0; count < MAX_TANKS; count++) {
    char name[PLAYER_NAME_LEN] = "";
    BYTE team;
    if (lv_playersIsInUse(count) == FALSE) {
      continue;
    }
    team = lv_playersGetTeamForOwner(count);
    if (team == NEUTRAL_TEAM) {
      continue;
    }
    lv_screenGetPlayerName(name, count, sizeof(name));
    lvOverviewAddPlayerChip(out, team, lv_screenTeamColour(team), name, lv_screenBotChip(count));
  }

  total = (g_lv->pb != NULL) ? lv_pillsGetNumPills(&g_lv->pb) : 0;
  for (count = 0; count < total; count++) {
    const pillbox *p = &g_lv->pb->item[count];
    if (lv_pillsIsActive(&g_lv->pb, (BYTE) (count + 1)) == FALSE) {
      continue;
    }
    lvOverviewCountPill(out, p->owner != NEUTRAL,
                        lv_playersGetTeamForOwner(p->owner), lvPillNumber(count));
  }

  total = (g_lv->bs != NULL) ? lv_basesGetNumBases(&g_lv->bs) : 0;
  for (count = 0; count < total; count++) {
    const base *b = &g_lv->bs->item[count];
    if (lv_basesIsActive(&g_lv->bs, (BYTE) (count + 1)) == FALSE) {
      continue;
    }
    lvOverviewCount(out, true, b->owner != NEUTRAL,
                    lv_playersGetTeamForOwner(b->owner));
  }
}

/* The base (0 up) the game shows the stock of for the tank in slot, or
 * LV_BASE_NEAR_NONE (lv_base_near.h): picked as the player's own client picks
 * it, against that player's alliances at the playhead and the
 * base_status_range in force there. A dead tank has none, as it has no place
 * on the map. The Tank panel's near base and the game screen's base bars
 * both come from here. */
static int screenNearBaseIndex(BYTE slot) {
  LvBaseNearItem items[MAX_BASES];
  BYTE mx = 0, my = 0, px = 0, py = 0, frame = 0;
  bool onBoat = FALSE;
  BYTE total;
  BYTE count;

  if (g_lv == NULL || g_lv->bs == NULL || slot >= MAX_TANKS ||
      !g_lv->gameViewHud[slot].alive) {
    return LV_BASE_NEAR_NONE;
  }
  lv_playersGetTankDetails(slot, &mx, &my, &px, &py, &frame, &onBoat);
  if (mx == 0 && my == 0) {
    return LV_BASE_NEAR_NONE;
  }
  total = lv_basesGetNumBases(&g_lv->bs);
  if (total > MAX_BASES) {
    total = MAX_BASES;
  }
  for (count = 0; count < total; count++) {
    const base *b = &g_lv->bs->item[count];
    items[count].active = lv_basesIsActive(&g_lv->bs, (BYTE) (count + 1)) != FALSE;
    items[count].friendly = (b->owner == NEUTRAL ||
                             lv_playersIsAllie(slot, b->owner) != FALSE);
    items[count].mapX = b->x;
    items[count].mapY = b->y;
  }
  /* The tank's world place, as the viewer has it: to a 16th of a square. */
  return lvBaseNearPick(items, total, ((long) mx << 8) + ((long) px << TANK_SHIFT_RIGHT2),
                        ((long) my << 8) + ((long) py << TANK_SHIFT_RIGHT2),
                        g_lv->rules.baseStatusRange);
}

/* The near base of the Tank panel (screenNearBaseIndex), into out. */
static void screenTankNearBase(int slot, LvTankStatus *out) {
  int pick = screenNearBaseIndex((BYTE) slot);
  if (pick == LV_BASE_NEAR_NONE) {
    return;
  }
  {
    const base *b = &g_lv->bs->item[pick];
    out->baseNear = 1;
    out->baseNum = (unsigned char) (pick + 1);
    out->baseValue[LV_BASE_GAUGE_SHELLS] = b->shells;
    out->baseValue[LV_BASE_GAUGE_MINES]  = b->mines;
    out->baseValue[LV_BASE_GAUGE_ARMOUR] = b->armour;
    out->baseFull[LV_BASE_GAUGE_SHELLS] = g_lv->rules.baseFullShells;
    out->baseFull[LV_BASE_GAUGE_MINES]  = g_lv->rules.baseFullMines;
    out->baseFull[LV_BASE_GAUGE_ARMOUR] = g_lv->rules.baseFullArmour;
  }
}

/* What the game screen's base bars show for the tank in slot: the stock of
 * the same base as the Tank panel's near base (screenNearBaseIndex), at the
 * playhead. Returns FALSE, with all three at 0, when no base is near or no
 * log is loaded; the bars then draw empty, as the game's do. The caller holds
 * the client mutex. */
bool lv_screenNearBaseStock(BYTE slot, BYTE *shells, BYTE *mines, BYTE *armour) {
  int pick = LV_BASE_NEAR_NONE;
  BYTE s = 0, m = 0, a = 0;

  if (g_lv != NULL && g_lv->logLoaded != FALSE) {
    pick = screenNearBaseIndex(slot);
  }
  if (pick != LV_BASE_NEAR_NONE) {
    const base *b = &g_lv->bs->item[pick];
    s = b->shells;
    m = b->mines;
    a = b->armour;
  }
  if (shells) *shells = s;
  if (mines)  *mines  = m;
  if (armour) *armour = a;
  return pick != LV_BASE_NEAR_NONE;
}

/* Copy out what the Tank panel shows (lv_tank_status.h): the selected tank's
   stocks against their caps, its builder and the pillboxes it carries. The
   selected tank is the viewer's own slot for it (lv_playersGetSelected), not
   "self". All of it is the state at the playback time, so it is right after
   a seek either way. The caller holds the client mutex. */
void lv_screenTankStatusSnapshot(LvTankStatus *out) {
  int slot;
  BYTE team;
  BYTE count;
  BYTE total;
  bool isOut = FALSE;
  bool isDead = FALSE;
  char name[PLAYER_NAME_LEN] = "";

  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    return;
  }
  slot = lv_playersGetSelected();
  slot = lvTankStatusSelected(slot, MAX_TANKS,
      (slot >= 0 && slot < MAX_TANKS) ? (lv_playersIsInUse((BYTE) slot) != FALSE) : false);
  if (slot < 0) {
    return;
  }

  out->selected = 1;
  out->slot = (unsigned char) slot;
  lv_screenGetPlayerName(name, (BYTE) slot, sizeof(name));
  snprintf(out->name, sizeof(out->name), "%s", name);
  out->chip = (unsigned char) lv_screenBotChip((BYTE) slot);
  team = lv_playersGetTeamForOwner((BYTE) slot);
  out->hasTeam = (team != NEUTRAL_TEAM);
  out->colour = lv_screenTeamColour(team);
  out->alive = g_lv->gameViewHud[slot].alive ? 1 : 0;
  out->hasStock = lvTankStockSeen ? 1 : 0;
  out->value[LV_TANK_GAUGE_SHELLS] = g_lv->tankInv[slot].shells;
  out->value[LV_TANK_GAUGE_MINES]  = g_lv->tankInv[slot].mines;
  out->value[LV_TANK_GAUGE_ARMOUR] = g_lv->tankInv[slot].armour;
  out->value[LV_TANK_GAUGE_TREES]  = g_lv->tankInv[slot].trees;
  out->full[LV_TANK_GAUGE_SHELLS] = g_lv->rules.tankFullShells;
  out->full[LV_TANK_GAUGE_MINES]  = g_lv->rules.tankFullMines;
  out->full[LV_TANK_GAUGE_ARMOUR] = g_lv->rules.tankFullArmour;
  out->full[LV_TANK_GAUGE_TREES]  = g_lv->rules.tankFullTrees;
  lv_playersGetLgmStatus((BYTE) slot, &isOut, &isDead);
  out->builderOut = isOut ? 1 : 0;
  out->builderDead = isDead ? 1 : 0;
  {
    long remain = 0;
    int  approx = 0;
    if (isDead && lv_screenBuilderReturn(slot, &remain, &approx)) {
      out->builderBack = 1;
      out->builderBackApprox = approx ? 1 : 0;
      out->builderBackMs = remain;
    }
  }

  total = (g_lv->pb != NULL) ? lv_pillsGetNumPills(&g_lv->pb) : 0;
  for (count = 0; count < total; count++) {
    const pillbox *p = &g_lv->pb->item[count];
    if (lv_pillsIsActive(&g_lv->pb, (BYTE) (count + 1)) == FALSE) {
      continue;
    }
    if (p->inTank != FALSE && p->owner == (BYTE) slot) {
      out->carriedPills++;
      out->carriedPillNumbers |= lvPillNumberBit(lvPillNumber(count));
    }
  }
  screenTankNearBase(slot, out);
}

int lv_screenPillSpots(LvPillSpot *out, int max) {
  BYTE count;
  BYTE total;
  int found = 0;
  /* The pillboxes the map draws: in the lag view, as the chosen player's
     screen had them (lv_lagViewPills), so each number stays on its
     pillbox. */
  struct pillsObj lagPills;
  pillboxes lagPb = &lagPills;
  pillboxes *pb;

  if (out == NULL || max <= 0 || g_lv == NULL || g_lv->logLoaded == FALSE ||
      g_lv->pb == NULL) {
    return 0;
  }
  pb = lv_lagViewPills(&lagPills) ? &lagPb : &g_lv->pb;
  total = lv_pillsGetNumPills(pb);
  for (count = 0; count < total && found < max; count++) {
    const pillbox *p = &(*pb)->item[count];
    int vx = 0, vy = 0;
    if (!lvPillLabelShown(lv_pillsIsActive(pb, (BYTE) (count + 1)) != FALSE,
                          p->inTank != FALSE)) {
      continue;
    }
    /* The view paints one square more than it shows on the right and at the
       bottom, for a smooth pan; a number there can show in part. */
    if (!lvPillViewSquare(p->x, p->y, g_lv->xOffset, g_lv->yOffset,
                          lv_screenGetSizeX(), lv_screenGetSizeY(), &vx, &vy)) {
      continue;
    }
    out[found].viewX = vx;
    out[found].viewY = vy;
    out[found].number = lvPillNumber(count);
    found++;
  }
  return found;
}

int lv_screenBaseSpots(LvPillSpot *out, int max) {
  BYTE count;
  BYTE total;
  int found = 0;

  if (out == NULL || max <= 0 || g_lv == NULL || g_lv->logLoaded == FALSE ||
      g_lv->bs == NULL) {
    return 0;
  }
  total = lv_basesGetNumBases(&g_lv->bs);
  if (total > MAX_BASES) {
    total = MAX_BASES;
  }
  for (count = 0; count < total && found < max; count++) {
    const base *b = &g_lv->bs->item[count];
    int vx = 0, vy = 0;
    if (lv_basesIsActive(&g_lv->bs, (BYTE) (count + 1)) == FALSE) {
      continue;
    }
    /* The same sums as the pillbox numbers: the view paints one square more
       on the right and at the bottom. */
    if (!lvPillViewSquare(b->x, b->y, g_lv->xOffset, g_lv->yOffset,
                          lv_screenGetSizeX(), lv_screenGetSizeY(), &vx, &vy)) {
      continue;
    }
    out[found].viewX = vx;
    out[found].viewY = vy;
    out[found].number = count + 1;
    found++;
  }
  return found;
}

/* The base the mouse over the Tank panel's base bars has selected (from 1),
   0 when the mouse is not over them; and the selection from before, which
   comes back when the mouse leaves. Only this selection gets the mark on
   the map (lv_screenSelectedBaseSquare). */
static int  s_hoverBase = 0;
static BYTE s_hoverPrevType = 0;
static BYTE s_hoverPrevItem = 0;

/* A new recording has no hover: the selection kept from the old one must
   not come back in it (lv_screenLoadPrepare). */
static void lv_screenHoverBaseReset(void) {
  s_hoverBase = 0;
  s_hoverPrevType = 0;
  s_hoverPrevItem = 0;
}

/* An item of the selection kept from before the hover, if the log still has
   it on the map. */
static bool screenItemStillThere(BYTE itemType, BYTE itemNum) {
  if (itemType == 1) {
    return g_lv->bs != NULL && itemNum < lv_basesGetNumBases(&g_lv->bs) &&
           lv_basesIsActive(&g_lv->bs, (BYTE) (itemNum + 1)) == TRUE;
  }
  if (itemType == 2) {
    return g_lv->pb != NULL && itemNum < lv_pillsGetNumPills(&g_lv->pb) &&
           lv_pillsIsActive(&g_lv->pb, (BYTE) (itemNum + 1)) == TRUE;
  }
  return false;
}

/* The Tank panel calls this each frame with the base under the mouse (from
   1), or 0 when the mouse is not over the bars, the bars are empty or the
   panel is not drawn. The base is selected while the mouse stays; when it
   leaves, the selection from before comes back. The caller holds the
   client mutex. */
void lv_screenHoverBase(int baseNum) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE) {
    s_hoverBase = 0;
    return;
  }
  if (baseNum == s_hoverBase) {
    return;
  }
  if (baseNum > 0) {
    if (s_hoverBase == 0) {
      s_hoverPrevType = g_lv->selectedItemType;
      s_hoverPrevItem = g_lv->selectedItem;
    }
    s_hoverBase = baseNum;
    lv_screenSelectItem(1, (BYTE) (baseNum - 1));
    return;
  }
  s_hoverBase = 0;
  if (screenItemStillThere(s_hoverPrevType, s_hoverPrevItem)) {
    g_lv->selectedItemType = s_hoverPrevType;
    g_lv->selectedItem = s_hoverPrevItem;
  } else {
    g_lv->selectedItemType = 0;
    g_lv->selectedItem = 0;
  }
  screenShowSelectedItem();
}

bool lv_screenSelectedBaseSquare(int *viewX, int *viewY) {
  const base *b;

  if (g_lv == NULL || g_lv->logLoaded == FALSE || g_lv->bs == NULL ||
      s_hoverBase == 0 || g_lv->selectedItemType != 1 ||
      g_lv->selectedItem != (BYTE) (s_hoverBase - 1) ||
      g_lv->selectedItem >= lv_basesGetNumBases(&g_lv->bs) ||
      lv_basesIsActive(&g_lv->bs, (BYTE) (g_lv->selectedItem + 1)) == FALSE) {
    return FALSE;
  }
  b = &g_lv->bs->item[g_lv->selectedItem];
  /* The same sums as the pillbox numbers: the view paints one square more
     on the right and at the bottom. */
  return lvPillViewSquare(b->x, b->y, g_lv->xOffset, g_lv->yOffset,
                          lv_screenGetSizeX(), lv_screenGetSizeY(), viewX, viewY);
}

int lv_screenPillAt(int xPos, int yPos, BYTE *owner, BYTE *armour, int *team) {
  int mapX = 0, mapY = 0;
  BYTE index;
  const pillbox *p;

  if (g_lv == NULL || g_lv->logLoaded == FALSE || g_lv->pb == NULL) {
    return 0;
  }
  /* The same square a click on the map picks
     (lv_screenMouseInformationClick). */
  if (!lvPillMapSquareAt(xPos, yPos, TILE_SIZE_X, g_lv->xOffset, g_lv->yOffset,
                         &mapX, &mapY) ||
      lv_pillsExistPos(&g_lv->pb, (BYTE) mapX, (BYTE) mapY) == FALSE) {
    return 0;
  }
  index = lv_pillsItemNumAt(&g_lv->pb, (BYTE) mapX, (BYTE) mapY);
  p = &g_lv->pb->item[index];
  if (owner != NULL) {
    *owner = p->owner;
  }
  if (armour != NULL) {
    *armour = p->armour;
  }
  if (team != NULL) {
    BYTE t = (p->owner == NEUTRAL) ? NEUTRAL_TEAM : lv_playersGetTeamForOwner(p->owner);
    *team = (t == NEUTRAL_TEAM) ? -1 : (int) t;
  }
  return lvPillNumber(index);
}

void lv_screenMouseClick(int xPos, int yPos) {
  div_t dt;        /* Used for integer division */
  int xClick;
  int yClick;

  if (g_lv->logLoaded == FALSE) {
    return;
  }
  dt = div(xPos, (16)); //screenSizeX
  xClick = (int) (dt.quot);
  dt = div(yPos, (16)); //screenSizeY
  yClick = (int) (dt.quot);

  // Who am I viewing?
  if (lv_playersChooseView(g_lv->xOffset + xClick, g_lv->yOffset + yClick) == TRUE) {
  } else if (lv_pillsChooseView(&g_lv->pb, g_lv->xOffset + xClick, g_lv->yOffset + yClick) == TRUE) {
  } else if (lv_basesChooseView(&g_lv->bs, g_lv->xOffset + xClick, g_lv->yOffset + yClick) == TRUE) {
  } else {
    return;
  }
  /* The player the click picked is the selected tank too. */
  lv_playersSetSelected(lv_playersGetSelf());
  /* A perspective that is on goes with the view to the new player. */
  lv_playersPerspectiveFollowSelf();
}

/* Select the tank in a slot: the Tank panel shows it and the map marks it.
   Nothing else changes: not "self", not whose view the map shows. A slot with
   no player in it changes nothing. The caller holds the client mutex. */
void lv_screenSelectTank(int slot) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE || slot < 0 || slot >= MAX_TANKS ||
      lv_playersIsInUse((BYTE) slot) == FALSE) {
    return;
  }
  lv_playersSetSelected(slot);
}

/* No tank is selected. The caller holds the client mutex. */
void lv_screenDeselectTank(void) {
  lv_playersSetSelected(-1);
}

/* The slot of the selected tank, or -1 for none or for one whose player is
   not in the game at the playback time. The caller holds the client mutex. */
int lv_screenSelectedTank(void) {
  int slot = lv_playersGetSelected();
  if (g_lv == NULL || g_lv->logLoaded == FALSE || slot < 0 || slot >= MAX_TANKS ||
      lv_playersIsInUse((BYTE) slot) == FALSE) {
    return -1;
  }
  return slot;
}

/* A Select Team click on the tank in a slot, where the click was on the
   tank's picture: that player is "self" and the selected tank, and a
   perspective that is on goes with it. lv_screenMouseClick does the same for
   the tank on a map square. The caller holds the client mutex. */
void lv_screenChooseTank(int slot) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE || slot < 0 || slot >= MAX_TANKS ||
      lv_playersIsInUse((BYTE) slot) == FALSE) {
    return;
  }
  lv_playersSetSelf((BYTE) slot);
  lv_playersSetSelected(slot);
  lv_playersPerspectiveFollowSelf();
}

/* Where Fast Forward would take playback from here, in the log's own time:
   the next snapshot, or the end of the log when there is none ahead. FALSE
   when it would not move: nothing loaded, playback at the end, or a live
   feed, whose next snapshot has not been written yet. The Controls panel
   states the jump with it; lv_screenFastForward itself plays on until the
   decoder meets that snapshot. */
bool lv_screenFastForwardTargetMs(uint32_t *ms) {
  if (g_lv == NULL || g_lv->logLoaded == FALSE || g_lv->isPlaying == FALSE ||
      lv_screenSpecIsLiveMode() == TRUE) {
    return FALSE;
  }
  {
    /* The load played the whole log, so the index holds every snapshot. */
    size_t   pos;
    uint32_t t = g_lv->timeRunning;
    BYTE     key;
    BYTE    *pTeams;
    if (lv_snapshotForward(&g_lv->snap, &pos, &t, &key, &pTeams) == TRUE &&
        t > g_lv->timeRunning) {
      *ms = t;
      return TRUE;
    }
  }
  if (g_lv->totalTimeMs <= g_lv->timeRunning) return FALSE;
  *ms = g_lv->totalTimeMs;
  return TRUE;
}

/* Play on to the next snapshot or the end of the log. A live feed that
   reaches its head first stops there: the head stays where it is until the
   host appends more, and it cannot while this holds the client mutex. */
void lv_screenFastForward() {
  bool available;

  s_seekSerial++;
  if (g_lv->isPlaying == TRUE && g_lv->fastForwarding == FALSE) {
    g_lv->fastForwarding = TRUE;
    available = lv_screenLogTick();
    while (available == FALSE && g_lv->isPlaying == TRUE &&
           s_logTickAtLiveHead == FALSE) {
      available = lv_screenLogTick();
    }
    g_lv->fastForwarding = FALSE;
  }
}

void lv_screenTankCentred(int enabled) {
  g_lv->centredTank = enabled;
}

void lv_screenSetHideLobby(int enabled) {
  bool want = enabled ? TRUE : FALSE;
  uint32_t start;
  if (want == s_hideLobby) return;
  s_hideLobby = want;
  /* Ticking it while the playhead sits in the lobby jumps to game start;
   * anywhere else, and on un-tick, nothing moves — only the scale relabels. */
  if (want == FALSE) return;
  if (g_lv == NULL || g_lv->logLoaded == FALSE) return;
  start = lv_windowStartMs();
  if (start > 0 && g_lv->timeRunning < start) {
    lv_screenSeekToAbsoluteMs(start);
  }
}

int lv_screenGetHideLobby(void) { return s_hideLobby ? 1 : 0; }

uint32_t lv_screenWindowStartMs(void) { return lv_windowStartMs(); }
uint32_t lv_screenWindowLenMs(void) { return lv_windowLenMs(); }

/* The snapshot Rewind goes back to from here: the last one before the
   playhead, and the one before that when the last is under a second back
   (or a second press would never get past it). FALSE when there is none.
   lv_screenRewind acts on it and lv_screenRewindTargetMs reports it, so the
   two cannot disagree. */
static bool lv_rewindPick(size_t *wantedPos, uint32_t *toTime, BYTE *key, BYTE **pTeams) {
  uint32_t currentTime = g_lv->timeRunning;
  uint32_t firstTime;

  if (lv_snapshotBackwards(&g_lv->snap, wantedPos, &currentTime, key, pTeams) == FALSE) {
    return FALSE;
  }
  if (currentTime > 1000 && (g_lv->timeRunning - currentTime) < 1000) {
    firstTime = currentTime;
    currentTime -= 1000;
    if (lv_snapshotBackwards(&g_lv->snap, wantedPos, &currentTime, key, pTeams) == FALSE) {
      currentTime = firstTime;
    }
  }
  *toTime = currentTime;
  return TRUE;
}

/* Where Rewind would take playback from here, in the log's own time. FALSE
   when there is nothing to go back to. With the lobby hidden it is never
   before the start of the game, where lv_screenRewind parks. */
bool lv_screenRewindTargetMs(uint32_t *ms) {
  size_t wantedPos;
  uint32_t toTime;
  BYTE key;
  BYTE *pTeams = NULL;

  if (g_lv == NULL || g_lv->logLoaded == FALSE) return FALSE;
  if (lv_rewindPick(&wantedPos, &toTime, &key, &pTeams) == FALSE) return FALSE;
  if (toTime < lv_windowStartMs()) toTime = lv_windowStartMs();
  *ms = toTime;
  return TRUE;
}

/* Put playback on a snapshot: what a rewind does once it knows which. */
static void lv_rewindApply(size_t wantedPos, uint32_t snapTime, BYTE key, BYTE *pTeams) {
  g_lv->timeRunning = snapTime;
  lv_logSetPosition(wantedPos);
  lv_blocksSetKey(key);
  lv_playersSetTeams(pTeams);
  /* Playback counts the kills after this snapshot again from here. */
  lv_snapshotGetTallies(&g_lv->snap, snapTime, g_lv->kills, g_lv->deaths);
  /* Playback posts the lines from here again; the events panel already
     holds them. */
  lv_windowEventsRewound();
  lv_processSnapshot();
  lv_snapshotRestoreDeathTimes(snapTime);
  /* The snapshot carries no rules: read them again at its time. */
  lv_rulesRefresh();
  lv_presRebuild(g_lv->timeRunning);
  g_lv->isPlaying = TRUE;
  g_lv->state = lv_lr_start;
  /* Rewinding parks the live-DVR view in the past (consumed next frame). */
  s_specSeekPark = true;
  if (wantedPos == 0) {
    lv_startOfLog();
  }
}

void lv_screenRewind() {
  uint32_t currentTime = g_lv->timeRunning;
  size_t wantedPos;
  bool available;
  BYTE key;
  BYTE *pTeams = NULL;

  s_seekSerial++;
  available = lv_rewindPick(&wantedPos, &currentTime, &key, &pTeams);
  if (available == TRUE) {
    /* A rewind never steps back into the hidden lobby; it parks at game start. */
    if (currentTime < lv_windowStartMs()) {
      lv_screenSeekToAbsoluteMs(lv_windowStartMs());
      return;
    }
    lv_rewindApply(wantedPos, currentTime, key, pTeams);
  }
}

/* The end of an animated rewind (lv_jump_anim.h). ms is the place
   lv_screenRewindTargetMs gave when the button was pressed; playback has
   since been moved to moments between, so lv_screenRewind would now pick
   another snapshot. This goes to that place the way lv_screenRewind went
   there: onto the snapshot at ms, or, when ms is the start of the game with
   the lobby hidden and no snapshot is at it, by the seek that parks there.
   Nothing is done when playback is not after ms. */
void lv_screenRewindToMs(uint32_t ms) {
  size_t snapPos;
  uint32_t snapTime;
  BYTE key;
  BYTE *pTeams = NULL;

  if (g_lv == NULL || g_lv->logLoaded == FALSE || ms >= g_lv->timeRunning) {
    return;
  }
  if (lv_snapshotFindByTime(&g_lv->snap, ms, &snapPos, &snapTime, &key, &pTeams) == TRUE &&
      snapTime == ms && ms >= lv_windowStartMs()) {
    s_seekSerial++;
    lv_rewindApply(snapPos, snapTime, key, pTeams);
    return;
  }
  lv_screenSeekToAbsoluteMs(ms);
}

void lv_screenGetLogProgress(size_t *currentPos, size_t *totalSize, uint32_t *currentTime, uint32_t *totalTime) {
  uint32_t start = lv_windowStartMs();
  uint32_t len   = lv_windowLenMs();
  uint32_t cur   = g_lv->timeRunning;
  *currentPos = lv_logGetCurrentPosition();
  *totalSize  = lv_logGetTotalSize();
  cur = (cur > start) ? (cur - start) : 0;
  if (cur > len) cur = len;
  *currentTime = cur;
  *totalTime   = len;
}

void lv_screenSeekToPosition(float ratio) {
  uint32_t start = lv_windowStartMs();
  uint32_t len   = lv_windowLenMs();
  if (len == 0) return;
  if (ratio < 0.0f) ratio = 0.0f;
  if (ratio > 1.0f) ratio = 1.0f;
  lv_screenSeekToAbsoluteMs(start + (uint32_t)(ratio * (float)len));
}

/* Tick the decoder on from where it is, as a forward seek does: start, tick
 * some (as many times as it takes, at most maxTicks a call; TRUE once it has
 * reached targetTime or the log has ended), then finish. */
static void lv_screenFastForwardStart(void) {
  g_lv->isPlaying = TRUE;
  /* A user scrub parks the live-DVR view in the past (consumed next frame),
     exactly as the restore path does. */
  s_specSeekPark = true;
  g_lv->fastForwarding = TRUE;
}

/* Take ticks of a wait in one go: what that many calls of lv_screenLogTick
 * would do while the reader waits, which reads nothing from the log. The clock
 * moves 20 ms a tick. The start delay counts down first, and the time limit
 * counts down on every tick that leaves the delay at 0, the tick that takes it
 * there included; a negative delay holds the limit. The shells are reset as
 * every tick resets them. ticks is at least 1 and at most the wait left. */
static void lv_screenSkipWaitTicks(uint32_t ticks) {
  uint32_t limitTicks;

  s_logTickAtLiveHead = FALSE;
  g_lv->timeRunning += 20u * ticks;
  if (g_lv->gmeStartDelay > 0) {
    if (ticks >= (uint32_t)g_lv->gmeStartDelay) {
      limitTicks = ticks - (uint32_t)g_lv->gmeStartDelay + 1u;
      g_lv->gmeStartDelay = 0;
    } else {
      g_lv->gmeStartDelay -= (int32_t)ticks;
      limitTicks = 0;
    }
  } else {
    limitTicks = (g_lv->gmeStartDelay == 0) ? ticks : 0;
  }
  if (g_lv->gmeLength > 0) {
    g_lv->gmeLength = (limitTicks >= (uint32_t)g_lv->gmeLength)
                          ? 0 : g_lv->gmeLength - (int32_t)limitTicks;
  }
  /* The ticks waited held no shells: the explosions kept go on. */
  lv_screenShellsReset(ticks);
  g_lv->waitLen = (unsigned short)(g_lv->waitLen - ticks);
  if (g_lv->waitLen == 0) {
    g_lv->state = lv_lr_start;
  }
}

static bool lv_screenFastForwardSome(uint32_t targetTime, uint32_t maxTicks) {
  uint32_t n = 0;
  while (g_lv->timeRunning < targetTime && g_lv->isPlaying == TRUE && n < maxTicks) {
    if ((g_lv->state == lv_lr_longwait || g_lv->state == lv_lr_shortwait) &&
        g_lv->waitLen > 1) {
      /* Nothing happens while the reader waits, so take the rest of the
         wait, or as much as the target needs, in one go. */
      uint32_t ticks = g_lv->waitLen;
      uint32_t toTarget = (targetTime - g_lv->timeRunning + 19u) / 20u;
      if (ticks > toTarget) {
        ticks = toTarget;
      }
      lv_screenSkipWaitTicks(ticks);
    } else {
      lv_screenLogTick();
    }
    n++;
  }
  return g_lv->timeRunning >= targetTime || g_lv->isPlaying == FALSE;
}

static void lv_screenFastForwardFinish(void) {
  g_lv->fastForwarding = FALSE;
  /* Same reason as the restore path: drain what the fast-forward queued so
     the newswire is not still scrolling out pre-seek text afterwards. */
  lv_messageDrainQueue();
  lv_rulesRefresh();
  lv_presRebuild(g_lv->timeRunning);
}

/* Seek playback to an absolute log time: restore the newest snapshot at or
 * before it, then fast-forward the decoder to the target.
 *
 * A forward seek restores only when that snapshot is ahead of the playhead.
 * Otherwise it ticks on from where it is: the decoder is a sequential state
 * machine and its current state is already the replay of everything up to
 * timeRunning, so ticking on to a later target lands in exactly the state a
 * restore-and-replay would produce, for only the ticks in between. The load
 * plays the whole log once, so every snapshot is in the index and a seek
 * either way decodes at most the few seconds after one. */
static void lv_screenSeekToAbsoluteMs(uint32_t targetTime) {
  size_t snapPos;
  uint32_t snapTime;
  BYTE key;
  BYTE *pTeams = NULL;
  bool haveSnap;

  s_seekSerial++;

  /* A target inside the tick playback is on. A forward seek to a time that
     is not a whole tick stops on the first tick at or past it, so a second
     seek to the same time (the seek slider's release after its last live
     apply) names a time just behind the playhead. The restore below would
     decode from the snapshot again to stop on this same tick. */
  if (g_lv->logLoaded == TRUE && targetTime < g_lv->timeRunning &&
      g_lv->timeRunning - targetTime < 20) {
    return;
  }

  /* Already there: nothing to decode, and no state to disturb. */
  if (targetTime == g_lv->timeRunning && g_lv->logLoaded == TRUE) {
    return;
  }
  /* The decode starts an explosion's longest life and two steps before
     the target (LV_SHS_SEEK_LEAD_MS), so the explosions on the map at the
     target were read from their start, and their dots are as forward play
     shows them (lv_screenShellsReset). This is longer than the lag
     history, so the lag view also has its frames when the seek ends,
     whether or not the view is on yet. Every seek takes this lead, with
     Hit Boxes on or off, as an explosion's first picture (lvHitboxDrawFrame)
     is drawn with them off too: the cost is about 50 more steps decoded. */
  haveSnap = lv_snapshotFindByTime(&g_lv->snap,
                                   (targetTime > LV_SHS_SEEK_LEAD_MS)
                                       ? targetTime - LV_SHS_SEEK_LEAD_MS : 0,
                                   &snapPos, &snapTime, &key, &pTeams);

  if (targetTime > g_lv->timeRunning && g_lv->logLoaded == TRUE &&
      !(haveSnap && snapTime > g_lv->timeRunning)) {
    /* One step on (the "." key) is play for the lag view's notice. */
    s_lagNoteOneStepSeek = (targetTime - g_lv->timeRunning <= LV_LAG_ENTRY_MS);
    lv_screenFastForwardStart();
    lv_screenFastForwardSome(targetTime, UINT32_MAX);
    lv_screenFastForwardFinish();
    s_lagNoteOneStepSeek = FALSE;
    return;
  }

  if (haveSnap) {
    g_lv->timeRunning = snapTime;
    /* The lag view's frames are of the time before the jump, so they go. A
       seek back would drop them on the next frame anyway, but a seek forward
       to a later snapshot would not. */
    lv_lagRingClear(&s_lagRing);
    lv_logSetPosition(snapPos);
    lv_blocksSetKey(key);
    /* Restore team colours before processing snapshot so that new players
       appearing in the snapshot get a valid team assigned instead of being
       overwritten with NO_TEAM_SET from the pre-snapshot pTeams. */
    lv_playersSetTeams(pTeams);
    /* The tallies as playback had counted them here, so the fast-forward
       below does not count the kills before the target a second time. */
    lv_snapshotGetTallies(&g_lv->snap, snapTime, g_lv->kills, g_lv->deaths);
    /* Playback posts the lines from here again; the events panel already
       holds them. */
    lv_windowEventsRewound();
    lv_processSnapshot();
    lv_snapshotRestoreDeathTimes(snapTime);
    /* The snapshot carries no rules: read them again at its time, so the
       fast-forward below starts from the values in force there. */
    lv_rulesRefresh();
    lv_presRebuild(g_lv->timeRunning);
    g_lv->isPlaying = TRUE;
    g_lv->state = lv_lr_start;

    /* Reset the scrolling-newswire marquee. Both the pending queue and
     * the visible cells carry forward across a seek; without this the
     * marquee keeps scrolling out characters from messages emitted
     * before the seek long after we've jumped past their time. The
     * fast-forward below re-queues every event between the snapshot
     * and the target. */
    lv_messageDestroy();
    lv_messageCreate();

    /* A user scrub parks the live-DVR view in the past (consumed next frame). */
    s_specSeekPark = true;

    /* Fast-forward from snapshot to target time */
    g_lv->fastForwarding = TRUE;
    while (g_lv->timeRunning < targetTime && g_lv->isPlaying == TRUE) {
      lv_screenLogTick();
    }
    g_lv->fastForwarding = FALSE;

    /* Drain whatever the fast-forward queued straight into the visible
     * cells. Without this, the user would have to wait for tens of
     * seconds of accumulated text to scroll past at wall-clock pace
     * before fresh events show up. After the drain the visible row
     * holds the tail of the [snapshot..target] message stream — i.e.
     * the most recent message(s) at the seek point — and the queue is
     * empty so the next live message starts scrolling in normally. */
    lv_messageDrainQueue();
    lv_rulesRefresh();
    lv_presRebuild(g_lv->timeRunning);
  }
}

/* --- Spectator live-DVR (declared in backend.h) ----------------------------
 * Head-time tracking (incremental, O(1) per record): following live
 * re-anchors the tracked head time to the decoder's true timeRunning after the
 * slam-to-head; while parked it extrapolates from the latest drained record's
 * game tick (20ms/tick) off that anchor. Any parked-time drift is wiped on the
 * next re-anchor (jump-to-live or reaching the head), so it only needs to be
 * monotonic and close. totalTimeMs is repointed at it so the existing
 * scrubber/seek math tracks the growing live head with no other change. */

static void lv_specHeadTimeFromDelta(void) {
  if (s_specHaveAnchor) {
    uint32_t d = (s_specHeadTick >= s_specAnchorTick)
                     ? (s_specHeadTick - s_specAnchorTick) : 0;
    g_lv->totalTimeMs = s_specAnchorMs + d * 20;
  }
}

static void lv_specReanchorAtHead(void) {
  s_specAnchorTick  = s_specHeadTick;
  s_specAnchorMs    = g_lv->timeRunning;
  s_specHaveAnchor  = true;
  g_lv->totalTimeMs = g_lv->timeRunning;
}

static void lv_specAdvanceToHead(void) {
  while (g_lv->isPlaying == TRUE &&
         lv_logGetCurrentPosition() < lv_logGetTotalSize()) {
    lv_screenLogTick();
  }
}

void lv_screenSpecSetLiveMode(bool on) {
  s_specLiveMode    = on;
  s_specFollowLive  = true;
  s_specSeekPark    = false;
  s_specHold        = false;
  s_specHeadTick    = 0;
  s_specAnchorTick  = 0;
  s_specAnchorMs    = 0;
  s_specHaveAnchor  = false;
  s_specPaceAccumMs = 0;
  s_specPaceLastMs  = 0;
  /* A stream is not a round with a lobby in front of it; drop any game-start
     offset left behind by a file loaded earlier in this session, and the
     slot names that came with it — a feed has no file to scan for its own. */
  s_gameStartMs     = 0;
  memset(s_slotNames, 0, sizeof(s_slotNames));
  if (on) {
    /* The seed left the decoder at the head; play by default. The first
       follow-live frame re-anchors head time once a record tick is known. */
    g_lv->playIsPlaying = TRUE;
  }
}

bool lv_screenSpecIsLiveMode(void) {
  return s_specLiveMode;
}

void lv_screenSpecNoteHeadTick(uint32_t gameTick) {
  /* Monotonic within a segment. A world reset (new lobby/map) regresses the tick
     below the head; the host detects that and calls lv_screenSpecResetSegment,
     which zeroes the head so the new segment's first tick is captured here. */
  if (gameTick >= s_specHeadTick) {
    s_specHeadTick = gameTick;
  }
}

uint32_t lv_screenSpecHeadTick(void) {
  return s_specHeadTick;
}

/* Reset the DVR at a segment boundary (a world reset: new lobby/map). The live
   buffer and decoder are rebuilt by the re-seed the host runs straight after
   this; here we drop the previous segment's seek index so scroll-back cannot
   cross into the old map, and restart the head/anchor/follow state so head-time
   tracking resumes from the new segment's first tick and the view follows the
   new head. Live-mode only — standalone .wbv playback never calls this. */
void lv_screenSpecResetSegment(void) {
  if (!s_specLiveMode) {
    return;
  }
  lv_snapshotDestroy(&g_lv->snap);
  g_lv->snap        = lv_snapshotCreate();
  /* The old round's pings are not the new round's, nor its tanks' turns. */
  lv_pingReset();
  lv_turnReset();
  s_firstWorldSnapKnown = FALSE;
  /* An animation of Rewind or Fast Forward that was running is a seek into
     the old segment: moving the serial drops it on its next frame, and the
     hold it put on playback ends now so this frame follows the new head. */
  s_seekSerial++;
  s_specHold        = false;
  s_specFollowLive  = true;
  s_specSeekPark    = false;
  s_specHeadTick    = 0;
  s_specAnchorTick  = 0;
  s_specAnchorMs    = 0;
  s_specHaveAnchor  = false;
  s_specPaceAccumMs = 0;
  s_specPaceLastMs  = 0;
}

void lv_screenSpecJumpToLive(void) {
  if (!s_specLiveMode) {
    return;
  }
  /* A seek like any other: it wins over a running animation of Rewind or
     Fast Forward, which lets go of playback where it is. */
  s_seekSerial++;
  lv_specAdvanceToHead();
  lv_specReanchorAtHead();
  s_specFollowLive = true;
  s_specSeekPark   = false;
}

void lv_screenSpecSetHold(bool on) {
  s_specHold = on;
}

void lv_screenSpecFrameUpdate(uint32_t nowMs) {
  bool playing;
  if (!s_specLiveMode) {
    return;
  }

  /* A scrubber drag or rewind parks the view in the past. */
  if (s_specSeekPark) {
    s_specSeekPark    = false;
    s_specFollowLive  = false;
    s_specPaceLastMs  = nowMs;
    s_specPaceAccumMs = 0;
  }

  /* An animation of Rewind or Fast Forward is moving playback, one step a
     frame: play nothing, or each step would be followed by a slam to the head
     or by paced ticks. The slider's end still follows the growing head, and
     the pace starts again from now when the hold ends. */
  if (s_specHold) {
    lv_specHeadTimeFromDelta();
    s_specPaceLastMs  = nowMs;
    s_specPaceAccumMs = 0;
    return;
  }

  playing = (g_lv->playIsPlaying == TRUE);

  if (s_specFollowLive) {
    if (playing) {
      lv_specAdvanceToHead();   /* slam to the live head */
      lv_specReanchorAtHead();  /* head time == true decoder time here */
    } else {
      lv_specHeadTimeFromDelta(); /* frozen; the head keeps growing */
    }
    s_specPaceLastMs = nowMs;
  } else {
    /* Parked: keep the slider's max tracking the growing head either way. */
    lv_specHeadTimeFromDelta();
    if (playing) {
      if (nowMs > s_specPaceLastMs) {
        s_specPaceAccumMs += (int32_t)(nowMs - s_specPaceLastMs);
      }
      s_specPaceLastMs = nowMs;
      if (s_specPaceAccumMs > 200) {
        s_specPaceAccumMs = 200; /* cap catch-up after a stall/hitch */
      }
      while (s_specPaceAccumMs >= 20 && g_lv->isPlaying == TRUE &&
             lv_logGetCurrentPosition() < lv_logGetTotalSize()) {
        lv_screenLogTick();
        s_specPaceAccumMs -= 20;
      }
      /* Paced playback reached the head -> resume following it. */
      if (lv_logGetCurrentPosition() >= lv_logGetTotalSize()) {
        lv_specReanchorAtHead();
        s_specFollowLive = true;
      }
    } else {
      s_specPaceLastMs = nowMs;
    }
  }
}

int32_t lv_screenGetGameTimeLeft() {
  return g_lv->gmeLength;
}

int32_t lv_screenGetGameStartDelay() {
  return g_lv->gmeStartDelay;
}


BYTE lv_screenGetNumPlayers() {
  return lv_playersGetNumPlayers();
}

void lv_screenGetPlayerName(char *name, BYTE playerNum, size_t destSize) {
  lv_playersGetPlayerName(playerNum, name, destSize);
}

bool lv_screenGetLoggedPlayerName(BYTE slot, char *dest, size_t destSize) {
  if (dest == NULL || destSize == 0) return FALSE;
  dest[0] = '\0';
  if (slot >= MAX_TANKS || s_slotNames[slot][0] == '\0') return FALSE;
  snprintf(dest, destSize, "%s", s_slotNames[slot]);
  return TRUE;
}

void lv_screenGetMapName(char *dest) {
  strncpy(dest, g_lv->mapName, sizeof(g_lv->mapName) - 1);
  dest[sizeof(g_lv->mapName) - 1] = '\0';
}

int lv_screenGetRoster(LvRosterRow *rows, int max) {
  int i, n;
  if (g_lv == NULL || rows == NULL) {
    return 0;
  }
  if (s_roster.count == 0) {
    /* No scan has run (it refuses a log with no length): the players now. */
    lv_rosterTakePlayers();
  }
  n = (s_roster.count < max) ? s_roster.count : max;
  for (i = 0; i < n; i++) {
    rows[i] = s_roster.row[i];
  }
  return n;
}

int32_t lv_screenGetCreateTime(void) {
  return (g_lv != NULL) ? g_lv->gmeCreateTime : 0;
}

/*********************************************************
*NAME:          lv_screenSaveMap
*AUTHOR:        John Morrison
*CREATION DATE:  5/2/99
*LAST MODIFIED: 31/10/99
*PURPOSE:
* Saves the map. Returns whether the operation was
* sucessful or not.
*
*ARGUMENTS:
*  fileName - path and filename to save
*  saveOwnerships - Do we save ownerships or not
*********************************************************/
bool lv_screenSaveMap(char *fileName, bool saveOwnerships) {
  return lv_mapWrite(fileName, &g_lv->mp, &g_lv->pb, &g_lv->bs, &g_lv->ss, saveOwnerships);
}


/* The team a pillbox's or base's owner is on, NEUTRAL_TEAM for nobody. */
static BYTE lvItemTeam(BYTE owner) {
  if (owner == NEUTRAL) {
    return NEUTRAL_TEAM;
  }
  return lv_playersGetTeamForOwner(owner);
}

BYTE lv_screenGetPillTeam(BYTE x, BYTE y, BYTE *pillHealth) {
  pillbox p;
  BYTE itemNum = lv_pillsItemNumAt(&g_lv->pb,(BYTE) (x+g_lv->xOffset), (BYTE) (y+g_lv->yOffset));

  p.owner = NEUTRAL;
  p.armour = 15;
  lv_pillsGetPill(&g_lv->pb, &p, (BYTE) (itemNum+1));
 *pillHealth = p.armour;
  return lvItemTeam(p.owner);
}

BYTE lv_screenGetBaseTeam(BYTE x, BYTE y) {
  base b;
  BYTE itemNum = lv_basesItemNumAt(&g_lv->bs, (BYTE) (x+g_lv->xOffset), (BYTE) (y+g_lv->yOffset));

  b.owner = NEUTRAL;
  lv_basesGetBase(&g_lv->bs, &b, (BYTE) (itemNum+1));
  return lvItemTeam(b.owner);
}

/* The dead bases someone holds (LvSceneFeed.deadBases): those with no
   armour left, which the base status crosses out. */
static void lvSceneDeadBases(LvSceneFeed *out) {
  BYTE i, total = lv_basesGetNumBases(&g_lv->bs);
  out->deadBaseCount = 0;
  for (i = 1; i <= total && out->deadBaseCount < LV_SCENE_MAX_ITEMS; i++) {
    base b;
    if (!lv_basesIsActive(&g_lv->bs, i)) continue;
    lv_basesGetBase(&g_lv->bs, &b, i);
    if (b.owner == NEUTRAL || b.armour != 0) continue;
    out->deadBases[out->deadBaseCount][0] = b.x;
    out->deadBases[out->deadBaseCount][1] = b.y;
    out->deadBaseCount++;
  }
}

/* The 3D view's pillboxes and bases (LvSceneFeed.items) in the colours the
   2D map draws them in with team colours on: each pillbox on the map in its
   team's entry, or the Neutral entry when nobody holds it, and each base in
   its team's, or marked as nobody's, which the 2D map draws with the game's
   neutral base tile even when the base is empty. */
static void lvSceneItems(LvSceneFeed *out) {
  BYTE i, total;
  /* The lag view's pillboxes while lv_screenSceneFeed has them, else the
     present. */
  pillboxes *pb = (s_viewPb != NULL) ? s_viewPb : &g_lv->pb;

  out->itemCount = 0;
  if (!out->teamColours) {
    return;
  }
  total = lv_pillsGetNumPills(pb);
  for (i = 1; i <= total && out->itemCount < LV_SCENE_MAX_ITEMS; i++) {
    pillbox p;
    LvSceneItem *item;
    if (!lv_pillsIsActive(pb, i)) continue;
    lv_pillsGetPill(pb, &p, i);
    if (p.inTank) continue;
    item = &out->items[out->itemCount++];
    item->mx = p.x;
    item->my = p.y;
    item->colour = lv_screenTeamColour(lvItemTeam(p.owner));
    item->neutralBase = 0;
  }
  total = lv_basesGetNumBases(&g_lv->bs);
  for (i = 1; i <= total && out->itemCount < LV_SCENE_MAX_ITEMS; i++) {
    base b;
    LvSceneItem *item;
    if (!lv_basesIsActive(&g_lv->bs, i)) continue;
    lv_basesGetBase(&g_lv->bs, &b, i);
    item = &out->items[out->itemCount++];
    item->mx = b.x;
    item->my = b.y;
    item->colour = lv_screenTeamColour(lvItemTeam(b.owner));
    item->neutralBase = b.owner == NEUTRAL ? 1 : 0;
  }
}
