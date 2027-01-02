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
*Name:          Log
*Filename:      log.c
*Author:        John Morrison
*CREATION DATE: 05/05/01
*LAST MODIFIED: 25/07/04
*Purpose:
*  Responsable for creating WinBolo log files
*********************************************************/

#include <stdio.h>
#include <string.h>
//#include <winsock2.h>
#include <SDL3/SDL.h>
#include "global.h"
#include "util.h"
#include "bolo_map.h"
#include "starts.h"
#include "pillbox.h"
#include "bases.h"
#include "log.h"
#include "game_sim.h"
#include "netpacks.h"
#include "zip.h"
#include "server_sim.h"
#include "control_event.h"  /* ControlEvent — serverSimFillEntitySyncEvent's out-parameter */
#include "attribution_track.h"
#include "scripts_record.h"
#include "overrun_record.h"  /* OVERRUN_RECORD_MAX_BYTES — log_OverrunStats' payload */
#include "slow_tick_record.h" /* SLOW_TICK_RECORD_BYTES — log_SlowTick's payload */
#include "bothost_record.h"  /* BOTHOST_RECORD_MAX_BYTES — log_BotHostData's payload */
#include "builder_check_record.h"  /* BUILDER_CHECK_RECORD_BYTES — log_BuilderCheck's payload */
#include "pause_record.h"     /* PAUSE_RECORD_BYTES, RESUME_RECORD_BYTES — log_Pause and log_Resume */
#include "log_internal.h"
#include "byte_order.h"
#include "../winbolonet/winbolonet_core.h"
#include "../common/wb_log.h"

zipFile logFile;               /* File to log to */
unsigned short logLastEvent; /* Last event logged. Increments each time there are no events */
unsigned short logNumEvents; /* Last event logged. Increments each time there are no events */
bool  logIsRunning;          /* Are we saving a log */
BYTE *logMem = NULL;
unsigned short logMemSize;   /* How much memory are we using */
BYTE logKey; /* Current log encryption key */
BYTE logOldKey; /* Old key needed for writing state */
bool logLastEmpty; /* Was the last log empty? */
/* Set when logWriteSnapshot writes a snapshot, cleared at the end of every
   logWriteTick: whether this tick's entry follows a snapshot. */
static bool logSnapshotWritten = FALSE;

logTanks logCheckTanks;

/* Last stock values written per tank, so log_TankSetStock only goes out when
 * one of the four changed. Same shape and lifetime as logCheckTanks: cleared
 * in logStart, and when a spectator ring attaches with no .wbv recording. */
typedef struct {
  BYTE shells;
  BYTE mines;
  BYTE armour;
  BYTE trees;
} logTankStock;
static logTankStock logCheckTankStocks[MAX_TANKS];

/* The account flags last written for each seat in the open recording, so
 * log_PlayerAccount goes out once for each player and again only when the
 * flags change. LOG_ACCOUNT_UNWRITTEN when the player in the seat has none
 * yet: set by logStart, and by a join, a quit and an empty seat. Used for the
 * .wbv only, as the record is. */
#define LOG_ACCOUNT_UNWRITTEN (-1)
static int logCheckAccounts[MAX_TANKS];

static void logAppendEvent(logitem itemNum, BYTE opt1, BYTE opt2, BYTE opt3, BYTE opt4, unsigned short short1, char *words);

/* Thread that owns the log writer. Captured at logStart. Every mutating
 * entry point bails if called from any other thread.
 *
 * Why: log.c keeps its writer state (logMem / logKey / logNumEvents / ...)
 * in file-static globals with no synchronisation. The bot worker pool
 * reaches logAddEvent via clientSimSyncFromSnapshot -> mapSetPos on each
 * bot's own ClientSim, and concurrent writers interleave bytes in logMem
 * and desync the XOR-key chain — the resulting .wbv opens, plays for
 * ~60s, then trips the viewer's lv-corrupt diagnostic. The owner check
 * makes those off-thread calls drop silently. */
static SDL_ThreadID logOwnerThread = 0;

/* While TRUE, the writer is recording a lobby segment: world-mutation
 * events queued via logAddEvent are dropped, and logWriteSnapshot emits
 * an empty world (no pills/bases/starts, all deep sea, no tanks). The
 * lobby roster — joins, leaves, team/ready/countdown, chat, votes —
 * passes through unchanged. handleLobbyEnter sets it on before the
 * opening snapshot; handleGameStart clears it before the rewriting
 * snapshot that establishes the real world for the running segment. */
static bool logLobbyMode = FALSE;

/* Opcodes that touch world state and must be suppressed during a lobby
 * segment. serverSimResetGameWorld and the lobby-time mapSetPos burst
 * would otherwise flood the lobby segment with map-cell deltas and
 * stale base/pill ownership churn — none of which makes sense against
 * the deep-sea lobby snapshot. */
static bool logitemMutatesWorld(logitem itemNum) {
  switch (itemNum) {
    case log_PlayerLocation:
    case log_LgmLocation:
    case log_MapChange:
    case log_Shell:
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
    case log_BaseSetOwner:
    case log_BaseSetStock:
    case log_PillSetOwner:
    case log_PillSetHealth:
    case log_PillSetPlace:
    case log_PillSetInTank:
    case log_LostMan:
    case log_KillPlayer:
    case log_PlayerDied:
    case log_PlayerRejoin:
    case log_TankSetStock:
    case log_TankSetModifiers:
    case log_EntityChange:
      return TRUE;
    default:
      return FALSE;
  }
}

void logSetLobbyMode(bool enabled) {
  logLobbyMode = enabled ? TRUE : FALSE;
}

/* Spectator ring tap. When logSpectatorRing is non-NULL, logAddEvent appends
 * each emitted event's plaintext to logSpectatorAcc and logWriteTick records
 * one ring tick per call (a keyframe snapshot body, or the accumulated event
 * bytes). All off by default — NULL ring means the tap costs nothing. */
static SpectatorRing *logSpectatorRing = NULL;
static ServerSim *logSpectatorSim = NULL;

/* The sim whose per-round attribution track logStop serializes into the .wbv.
 * Captured in logStart; NULL means no track member is written. */
static ServerSim *logSsim = NULL;

/* Offers one seat's account flags to the recording. logAppendEvent drops them
 * when they are the ones last written. A seat with nobody in it has none, and
 * is marked so the next player there gets a record. */
static void logOfferAccount(BYTE slot) {
  players *plrs = &serverSimGetGameSim(logSsim)->plyrs;

  if (slot >= MAX_TANKS || *plrs == NULL) {
    return;
  }
  if (serverSimIsPlayerConnected(logSsim, slot) == FALSE ||
      playersIsInUse(plrs, slot) == FALSE) {
    logCheckAccounts[slot] = LOG_ACCOUNT_UNWRITTEN;
    return;
  }
  logAppendEvent(log_PlayerAccount, slot, playersGetAccountFlags(plrs, slot), 0, 0, 0, NULL);
}

/* See log.h. */
void logAddPlayerAccounts(ServerSim *ssim) {
  BYTE slot;

  if (logIsRunning == FALSE || logMem == NULL || ssim == NULL || ssim != logSsim) {
    return;
  }
  for (slot = 0; slot < MAX_TANKS; slot++) {
    logOfferAccount(slot);
  }
}
static BYTE logSpectatorAcc[LOG_MEMORY_BUFFER_SIZE]; /* this tick's plaintext events */
static int logSpectatorAccLen = 0;

/* Records that wait behind a full logMem. A paused game runs no tick, so no
 * logWriteTick writes logMem while it is paused, and a long pause with many
 * chat lines, votes, joins and leaves can add more than logMem holds. Those
 * records are kept here, in the order they were added, in place of being
 * dropped. While any record waits here, every new record goes behind it, so
 * the order in the file is the order the records were added.
 *
 * Nothing is written for them on their own: each time logWriteEvents writes
 * logMem as an entry, logBacklogRefill moves as many whole records from the
 * front of this store into logMem as one entry takes, and the next
 * logWriteTick writes them as its entry. So the file has the same entries,
 * one a tick, and a record from here is written up to a few ticks after the
 * one it was added in. logStop writes all of it before the file closes.
 *
 * The records are plaintext, framed [type][u16 big-endian length][payload]
 * as in logMem. The store grows to LOG_BACKLOG_MAX bytes; a record that
 * would take it past that is dropped, as a record that did not fit in logMem
 * was dropped before, and the first such drop of a recording is reported
 * once. It is written only by the thread that writes logMem. */
#define LOG_BACKLOG_MAX (4u * 1024u * 1024u)
static BYTE  *logBacklog = NULL;
static size_t logBacklogHead = 0;  /* offset of the first waiting byte */
static size_t logBacklogLen = 0;   /* bytes waiting, from logBacklogHead */
static size_t logBacklogCap = 0;   /* bytes allocated */
static bool   logBacklogDropReported = FALSE;

/* Frees the store. The records in it, if any, are lost. */
static void logBacklogRelease(void) {
  if (logBacklog != NULL) {
    free(logBacklog);
  }
  logBacklog = NULL;
  logBacklogHead = 0;
  logBacklogLen = 0;
  logBacklogCap = 0;
}

/* Makes room for need more bytes behind the waiting ones. FALSE when that
 * would take the store past LOG_BACKLOG_MAX or the memory cannot be had. */
static bool logBacklogReserve(size_t need) {
  size_t newCap;
  BYTE *grown;

  if (logBacklogLen + need > LOG_BACKLOG_MAX) {
    return FALSE;
  }
  if (logBacklogHead + logBacklogLen + need <= logBacklogCap) {
    return TRUE;
  }
  /* Move the waiting bytes to the front before growing. */
  if (logBacklogHead > 0) {
    memmove(logBacklog, logBacklog + logBacklogHead, logBacklogLen);
    logBacklogHead = 0;
    if (logBacklogLen + need <= logBacklogCap) {
      return TRUE;
    }
  }
  newCap = (logBacklogCap > 0) ? logBacklogCap * 2 : LOG_MEMORY_BUFFER_SIZE;
  while (newCap < logBacklogLen + need) {
    newCap *= 2;
  }
  if (newCap > LOG_BACKLOG_MAX) {
    newCap = LOG_BACKLOG_MAX;
  }
  grown = (BYTE *) realloc(logBacklog, newCap);
  if (grown == NULL) {
    return FALSE;
  }
  logBacklog = grown;
  logBacklogCap = newCap;
  return TRUE;
}

/* A record was dropped because the store is full. Reported once a
 * recording, through the server's log. */
static void logBacklogNoteDrop(void) {
  if (logBacklogDropReported == FALSE) {
    logBacklogDropReported = TRUE;
    WB_LOG_WARN(WB_LOG_CAT_SERVER,
                "recording: no room to keep more records waiting to be "
                "written (%u bytes wait); records are being dropped from "
                "the recording",
                (unsigned) logBacklogLen);
  }
}

/* Moves whole records from the front of the store into logMem, as many as
 * logAppendEvent would take into it, so the next entry written holds them.
 * Frees the store once it is empty. */
static void logBacklogRefill(void) {
  while (logBacklogLen >= 3 &&
         logMemSize + LOG_EVENT_MAX_BYTES < LOG_MEMORY_BUFFER_SIZE &&
         logNumEvents < 0xFFFF) {
    const BYTE *rec = logBacklog + logBacklogHead;
    size_t recLen = 3 + (((size_t) rec[1] << 8) | rec[2]);
    if (recLen > logBacklogLen || recLen > LOG_EVENT_MAX_BYTES) {
      /* Not a record this file wrote: drop the rest rather than write it. */
      logBacklogLen = 0;
      break;
    }
    memcpy(logMem + logMemSize, rec, recLen);
    logMemSize = (unsigned short) (logMemSize + recLen);
    logNumEvents++;
    logBacklogHead += recLen;
    logBacklogLen -= recLen;
  }
  if (logBacklogLen == 0) {
    logBacklogRelease();
  }
}

bool logHasBacklog(void) {
  return logBacklogLen > 0;
}

void logSetSpectatorRing(SpectatorRing *ring, ServerSim *sim) {
  logSpectatorRing = ring;
  logSpectatorSim = sim;
  logSpectatorAccLen = 0;
  /* Prime the per-tank change-gating baseline so the ring's first
     log_PlayerLocation events emit against a clean slate — the same reset
     logStart does for the .wbv path. Only when no .wbv is recording: an active
     .wbv already owns and maintains logCheckTanks, and the ring shares that
     same gating, so wiping it mid-stream would corrupt the .wbv's location
     deltas. The owner-thread pin is left to logWriteTick's first-call capture
     (the tick thread), exactly as the .wbv path relies on. */
  if (ring != NULL && logIsRunning == FALSE) {
    int count;
    for (count = 0; count < MAX_TANKS; count++) {
      logCheckTanks.item[count].mx = 0;
      logCheckTanks.item[count].my = 0;
      logCheckTanks.item[count].pxy = 0;
      logCheckTanks.item[count].opt = 0;
      logCheckTankStocks[count].shells = 0;
      logCheckTankStocks[count].mines = 0;
      logCheckTankStocks[count].armour = 0;
      logCheckTankStocks[count].trees = 0;
    }
  }
}

bool logHasSpectatorRing(void) {
  return logSpectatorRing != NULL;
}

/* Run at the top of every logWriteTick, before this tick's accounting. Gives a
 * caller that produced log events off the recording thread somewhere to emit
 * them from: logAddEvent drops writes from any thread but the one logWriteTick
 * pinned, so an event queued here lands in this tick's LOG_EVENT frame instead
 * of being discarded. Deliberately not cleared by logCreate — that runs from
 * serverSimCreate, so a background-menu sim created after the hook was
 * installed would disarm it. The registered function lives in a module that is
 * never unloaded, and it guards itself when there is nothing to do. */
static void (*logPreTickHook)(void) = NULL;

void logSetPreTickHook(void (*fn)(void)) {
  logPreTickHook = fn;
}

/* Run by logStop while the log is still open (see log.h). Install-only, for
 * the reason logPreTickHook is. */
static void (*logStopHook)(ServerSim *ssim) = NULL;

void logSetStopHook(void (*fn)(ServerSim *ssim)) {
  logStopHook = fn;
}

/*********************************************************
*NAME:          logCreate
*AUTHOR:        John Morrison
*CREATION DATE: 5/5/01
*LAST MODIFIED: 5/5/01
*PURPOSE:
* Creates the log subsystem
*
*ARGUMENTS:
*  
*********************************************************/
void logCreate() {
  logFile = NULL;
  logLastEvent = 0;
  logIsRunning = FALSE;
  logNumEvents = 0;
  logMem = malloc(LOG_MEMORY_BUFFER_SIZE);
  logMemSize = 0;
  logBacklogRelease();
  logBacklogDropReported = FALSE;
  logKey = 0;
  logOldKey = 0;
  logLobbyMode = FALSE;
}

/*********************************************************
*NAME:          logWriteEmpty
*AUTHOR:        John Morrison
*CREATION DATE: 05/05/01
*LAST MODIFIED: 25/07/04
*PURPOSE:
* Writes the nothing happened for X ticks to the log file
*
*ARGUMENTS:
*  
*********************************************************/
void logWriteEmpty() {
  BYTE data[3];
  if (logIsRunning == TRUE) {
    if (logLastEvent > 0) {
      if (logLastEvent < LOG_SIZE_LONG_DIFF) {
        data[0] = LOG_NOEVENTS;
        data[1] = (BYTE) logLastEvent;
        zipWriteInFileInZip(logFile, data, 2);
      } else {
        /* Little-endian, as every recording made so far has it */
        data[0] = LOG_NOEVENTS_LONG;
        byteOrderPutLe16(data + 1, logLastEvent);
        zipWriteInFileInZip(logFile, data, 3);
      }
    }
    logOldKey = logKey;
    logLastEvent = 0;
  }
}

/*********************************************************
*NAME:          logWriteTick
*AUTHOR:        John Morrison
*CREATION DATE: 05/05/01
*LAST MODIFIED: 25/07/04
*PURPOSE:
* Called every tick. Logs stuff if required
*
*ARGUMENTS:
*  
*********************************************************/
void logWriteTick() {
  BYTE savedKey = logOldKey;

  /* First call pins the owner thread; logStart clears the pin so the next
   * logWriteTick re-pins it per log. logWriteTick is only ever called from
   * the SDL timer thread (serverSimLogTick / simRunHalfStep), so capturing
   * here pins the thread that does the writing — capturing at logStart
   * would pin whichever thread happened to open the log and drop every
   * subsequent logAddEvent.
   *
   * The lobby log opens from the pre-tick hook below
   * (serverDedicatedLogDrain -> handleLobbyEnter), i.e. from inside this
   * call: logStart clears the pin, so the log_LobbyEnter /
   * log_PlayerJoined writes that follow run with logOwnerThread back at 0
   * for the remainder of this tick, on the very timer thread that pinned
   * it a moment earlier and will re-pin it next tick. The no-lobby path is
   * the one that still opens its log off the timer thread — logStart from
   * main() during the sync-replay of CTRL_GAME_PHASE_RUNNING inside
   * serverDedicatedLogInstall — but that call only writes the header, and
   * the worker pool isn't running yet, so that window has no concurrent
   * writers either. */
  if (logOwnerThread == 0) {
    logOwnerThread = SDL_GetCurrentThreadID();
  }

  /* Owner is pinned, nothing is written yet: the point where a deferred
     emission can queue events that this tick's accounting will frame. */
  if (logPreTickHook != NULL) {
    logPreTickHook();
  }

  /* Each player's account flags, in every state the server ticks in. After
     the hook, which opens the lobby's recording and writes its joins: a
     player's flags follow the join they belong to. Here rather than where
     the flags are set, because a sign-in is confirmed in several places and
     some time after the join. */
  logAddPlayerAccounts(logSsim);

  /* Spectator ring tap: record one ring tick for the registered sim, using the
     tick's accumulated events or a fresh keyframe. Fires whenever a ring is
     registered, independent of .wbv recording — a normal (non-recording) server
     still feeds connecting spectators. The .wbv logMem path below stays gated on
     logIsRunning. */
  {
    if (logSpectatorRing != NULL && logSpectatorSim != NULL) {
      uint32_t gameTick = serverSimGetTick(logSpectatorSim);
      if (spectatorRingNeedsKeyframe(logSpectatorRing, gameTick) == true) {
        /* Ring keyframe = [u32 bodyLen][world snapshot body][u32 ctrlLen]
           [control snapshot] (big-endian lengths). The world body is the same
           plaintext logSerializeSnapshotBody writes to the .wbv; the control
           snapshot is the serverSimSyncSubscriber-equivalent roster / score /
           team / phase / lobby / vote / balance state a delayed joiner needs.
           Both serializers write straight into their final slots to avoid a
           second copy. Ring-only — the .wbv path below is untouched. */
        BYTE *combined = (BYTE *) malloc(LOG_SNAPSHOT_BODY_MAX +
                                         LOG_CONTROL_SNAPSHOT_MAX + 8);
        if (combined != NULL) {
          int bodyLen = logSerializeSnapshotBody(logSpectatorSim, combined + 4,
                                                 LOG_SNAPSHOT_BODY_MAX);
          int ctrlLen = -1;
          if (bodyLen >= 0) {
            ctrlLen = serverSimSerializeControlSnapshot(
                logSpectatorSim, combined + 8 + bodyLen,
                LOG_CONTROL_SNAPSHOT_MAX);
          }
          /* Skip the keyframe entirely on either failure rather than record a
             truncated one (mirrors the original bodyLen >= 0 guard). */
          if (bodyLen >= 0 && ctrlLen >= 0) {
            int cpos = 4 + bodyLen;
            combined[0] = (BYTE) (((uint32_t) bodyLen >> 24) & 0xFF);
            combined[1] = (BYTE) (((uint32_t) bodyLen >> 16) & 0xFF);
            combined[2] = (BYTE) (((uint32_t) bodyLen >> 8) & 0xFF);
            combined[3] = (BYTE) ((uint32_t) bodyLen & 0xFF);
            combined[cpos + 0] = (BYTE) (((uint32_t) ctrlLen >> 24) & 0xFF);
            combined[cpos + 1] = (BYTE) (((uint32_t) ctrlLen >> 16) & 0xFF);
            combined[cpos + 2] = (BYTE) (((uint32_t) ctrlLen >> 8) & 0xFF);
            combined[cpos + 3] = (BYTE) ((uint32_t) ctrlLen & 0xFF);
            spectatorRingRecordTick(logSpectatorRing, gameTick, true, combined,
                                    cpos + 4 + ctrlLen);
          }
          free(combined);
        }
      } else {
        spectatorRingRecordTick(logSpectatorRing, gameTick, false,
                                logSpectatorAcc, logSpectatorAccLen);
      }
      logSpectatorAccLen = 0;
    }
  }

  if (logIsRunning == TRUE) {
    if (logNumEvents > 0) {
      logWriteEmpty();
      logWriteEvents(savedKey);
      logLastEmpty = FALSE;
    } else {
      logLastEvent++;
      if (logLastEvent == 63000) {
        logLastEmpty = FALSE;
        logWriteEmpty();
      }
    }
    logOldKey = logKey;
  }
  logSnapshotWritten = FALSE;
}

bool logSnapshotWrittenThisTick(void) {
  return logSnapshotWritten;
}

/*********************************************************
*NAME:          logWriteEvents
*AUTHOR:        John Morrison
*CREATION DATE: 05/05/01
*LAST MODIFIED: 25/07/04
*PURPOSE:
* Writes any memory written events to the log file
*
*ARGUMENTS:
*  key - Key to use to write events header
*********************************************************/
void logWriteEvents(BYTE key) {
  BYTE data[3];

  if (logNumEvents > 0) {
    if (logNumEvents < LOG_SIZE_LONG_DIFF) {
      data[0] = LOG_EVENT;
      data[1] = (BYTE) logNumEvents;
      zipWriteInFileInZip(logFile, data, 2);
    } else {
      /* Little-endian, as every recording made so far has it */
      data[0] = LOG_EVENT_LONG;
      byteOrderPutLe16(data + 1, logNumEvents);
      zipWriteInFileInZip(logFile, data, 3);
    }
    zipWriteInFileInZip(logFile, logMem, logMemSize);
    logMemSize = 0;
    logNumEvents = 0;
    /* Records that waited behind logMem are the next entry's. */
    if (logBacklog != NULL) {
      logBacklogRefill();
    }
  }
}

/*********************************************************
*NAME:          logStop
*AUTHOR:        John Morrison
*CREATION DATE: 5/5/01
*LAST MODIFIED: 5/5/01
*PURPOSE:
* Stops logging if we are
*
*ARGUMENTS:
*  
*********************************************************/
void logStop() {
  BYTE data[2];

  if (logIsRunning == TRUE && logMem != NULL) {
    /* The events no logWriteTick has written yet, then the stop hook's, are
       written now as one last entry, the same LOG_EVENT entry a tick writes.
       The waiting ones are events added after the last tick: a record the
       server adds between frames, or the log_Pause of a game that is paused
       as its log closes, since a paused game runs no tick. With none of
       either no entry is written, and the file ends as it did before.
       Records still waiting behind logMem after a long pause are written too,
       in as many more entries as they take: the recording is ending, so the
       extra 20 ms steps a reader plays for them come after the last tick. */
    size_t keptBytes;
    /* Flags that changed after the last tick. */
    logAddPlayerAccounts(logSsim);
    keptBytes = (size_t) logMemSize + logBacklogLen;
    if (logStopHook != NULL && logSsim != NULL) {
      /* logAddEvent takes events from the owner thread only, and logStop can
         run on another one, so this thread is the owner for the call. */
      SDL_ThreadID savedOwner = logOwnerThread;
      logOwnerThread = SDL_GetCurrentThreadID();
      logStopHook(logSsim);
      logOwnerThread = savedOwner;
    }
    if ((size_t) logMemSize + logBacklogLen > keptBytes) {
      /* logAddEvent also put the hook's events in the spectator buffer.
       * The tick write empties that buffer when it gives it to the ring;
       * this entry has no tick write, so empty it here. */
      logSpectatorAccLen = 0;
    }
    /* Each logWriteEvents moves the next waiting records into logMem. */
    while (logNumEvents > 0) {
      logWriteEmpty();
      logWriteEvents(logOldKey);
      logOldKey = logKey;
    }
  }

  if (logIsRunning == TRUE) {
    logWriteEmpty();
    data[0] = LOG_QUIT;
    data[1] = LOG_QUIT;
    zipWriteInFileInZip(logFile, data, 2);
    zipCloseFileInZip(logFile);            /* closes log.dat */
    if (logSsim != NULL) {
      /* Second member: the round's attribution track (header + record stream),
       * DEFLATE-compressed alongside log.dat. Written even when the record
       * stream is empty so every logged round carries a track member. */
      size_t tlen = 0; uint32_t trec = 0; bool ttrunc = false;
      const uint8_t *tbuf = serverSimGetTrackBuffer(logSsim, &tlen, &trec, &ttrunc);
      const AttrSlotIdentity *tids = serverSimGetTrackIdentity(logSsim);
      AttrTrackHeader hdr;
      memset(&hdr, 0, sizeof hdr);
      memcpy(hdr.magic, ATTRIBUTION_TRACK_MAGIC, 4);   /* 4 bytes, no NUL */
      hdr.version     = ATTRIBUTION_TRACK_VERSION;
      hdr.truncated   = ttrunc ? 1 : 0;
      hdr.slotCount   = MAX_TANKS;
      memcpy(hdr.slots, tids, sizeof hdr.slots);
      hdr.recordCount = trec;
      zip_fileinfo zi;
      memset(&zi, 0, sizeof zi);
      if (zipOpenNewFileInZip(logFile, ATTRIBUTION_TRACK_MEMBER, &zi,
                              NULL, 0, NULL, 0, "",
                              Z_DEFLATED, Z_DEFAULT_COMPRESSION) == Z_OK) {
        BYTE hbuf[sizeof hdr];
        attrTrackEncodeHeader(hbuf, &hdr);
        zipWriteInFileInZip(logFile, hbuf, (unsigned)sizeof hbuf);
        if (tbuf != NULL && tlen > 0) {
          /* Encode a chunk of whole records at a time */
          BYTE chunk[4096];
          size_t off = 0;
          size_t used = 0;
          while (off < tlen) {
            size_t sz = attrTrackRecordSize(tbuf[off]);
            if (sz == 0 || off + sz > tlen) {
              break;
            }
            if (used + sz > sizeof chunk) {
              zipWriteInFileInZip(logFile, chunk, (unsigned)used);
              used = 0;
            }
            attrTrackEncodeRecord(chunk + used, tbuf + off);
            used += sz;
            off += sz;
          }
          if (used > 0) {
            zipWriteInFileInZip(logFile, chunk, (unsigned)used);
          }
          if (off != tlen) {
            /* The header's recordCount is already written and counts the
             * whole buffer; the member now holds fewer records than it says. */
            WB_LOG_WARN(WB_LOG_CAT_SERVER,
                        "attribution track: stopped at byte %zu of %zu on tag %u, %zu bytes dropped",
                        off, tlen, (unsigned)tbuf[off], tlen - off);
          }
        }
        zipCloseFileInZip(logFile);
        WB_LOG_INFO(WB_LOG_CAT_SERVER,
                    "attribution track: recordCount=%u bytes=%zu truncated=%d",
                    trec, (size_t)(sizeof hdr + tlen), (int)ttrunc);
      }
      /* Third member: the scripts the round ran, as the scenario host
       * described them at round boot. Only a round that ran scripts has
       * any text, so any other round's archive has no such member. */
      size_t slen = 0;
      const char *stext = serverSimGetScenarioRecordText(logSsim, &slen);
      if (stext != NULL && slen > 0) {
        zip_fileinfo si;
        memset(&si, 0, sizeof si);
        if (zipOpenNewFileInZip(logFile, SCRIPTS_RECORD_MEMBER, &si,
                                NULL, 0, NULL, 0, "",
                                Z_DEFLATED, Z_DEFAULT_COMPRESSION) == Z_OK) {
          zipWriteInFileInZip(logFile, stext, (unsigned)slen);
          zipCloseFileInZip(logFile);
          WB_LOG_INFO(WB_LOG_CAT_SERVER, "scripts record: bytes=%zu", slen);
        }
        /* The text described this recording's round and has now been
         * written into it. Cleared here rather than when the scenario host
         * detaches, because a host that leaves mid-round detaches before its
         * log is closed. A later round that boots scripts sets it again; a
         * later round on a map with no host attached, which nothing else
         * would clear it for, records none. */
        serverSimSetScenarioRecordText(logSsim, NULL, 0);
      }
      /* Fourth member: the ground heights of the map the round was played
       * on, for the viewer to shade the replay with. Heights do not change
       * during a round, so the ones the sim holds now are the ones it
       * started with. A flat map writes none. */
#ifdef WINBOLO_HEIGHTS
      if (serverSimMapHasHeights(logSsim)) {
        BYTE *heights = (BYTE *)malloc(LOG_HEIGHTS_MEMBER_LEN);
        zip_fileinfo hi;
        memset(&hi, 0, sizeof hi);
        if (heights != NULL &&
            serverSimCopyMapHeights(logSsim, heights, LOG_HEIGHTS_MEMBER_LEN) &&
            zipOpenNewFileInZip(logFile, LOG_HEIGHTS_MEMBER, &hi,
                                NULL, 0, NULL, 0, "",
                                Z_DEFLATED, Z_DEFAULT_COMPRESSION) == Z_OK) {
          zipWriteInFileInZip(logFile, heights, LOG_HEIGHTS_MEMBER_LEN);
          zipCloseFileInZip(logFile);
        }
        free(heights);
      }
#endif
    }
    zipClose(logFile, "WinBolo Log File");
  }
  logIsRunning = FALSE;
  /* Written above when a log was open; nothing waits for a closed one. */
  logBacklogRelease();
  logBacklogDropReported = FALSE;
  /* Intentionally do NOT touch logLobbyMode here. logStart calls
   * logStop at its top, so resetting the flag would wipe out an
   * immediately-preceding logSetLobbyMode(TRUE) before the opening
   * snapshot ever reads it. The flag's lifecycle is owned by the
   * explicit logSetLobbyMode callers (handleLobbyEnter sets TRUE
   * before logStart; handleGameStart clears it before the rewriting
   * snapshot). Process-level state stays clean because logCreate
   * initialises it FALSE. */
}

/*********************************************************
*NAME:          logIsRecording
*AUTHOR:        John Morrison
*CREATION DATE: 5/5/01
*LAST MODIFIED: 5/5/01
*PURPOSE:
* Returns if we are reocrding or not
*
*ARGUMENTS:
*  
*********************************************************/
bool logIsRecording() {
  return logIsRunning;
}


/*********************************************************
*NAME:          logAddToMemory
*AUTHOR:        John Morrison
*CREATION DATE: 5/5/01
*LAST MODIFIED: 5/5/01
*PURPOSE:
*
*
*ARGUMENTS:
*	memPos -
*	data   -
*	dataLen -
*********************************************************/
void logAddToMemory(BYTE *memPos, const void *dataIn, BYTE dataLen) {
  const BYTE *data = (const BYTE *)dataIn;
  BYTE count = 0;

  while (count < dataLen) {
    *(memPos+count) = *(data+count) ^ logKey;
    count++;
  }
}

/*********************************************************
*NAME:          logSerializeEvent
*AUTHOR:        John Morrison
*PURPOSE:
* Writes a single event's plaintext bytes (no XOR) into out, framed as
* [type][u16 big-endian payload length][payload]: the event-code byte, then
* the payload byte count as a big-endian u16, then that event type's payload
* in the exact order, lengths and values logAddEvent's switch produces.
* Variable-length events append their pascal string as words[0]+1 plaintext
* bytes. Returns the number of bytes written (3 + payload length), or 0 for an
* unknown event type (nothing written, no framing). Does not touch logKey,
* logMem, logNumEvents or call logCheckTankSame.
*
*ARGUMENTS:
*  itemNum - Item number to serialize
*  opt1    - Option argument 1
*  opt2    - Option argument 2
*  opt3    - Option argument 3
*  opt4    - Option argument 4
*  short1  - Short optional argument
*  words   - Char* optional argument (pascal string)
*  out     - Destination buffer (must hold up to LOG_EVENT_MAX_BYTES bytes)
*********************************************************/
static int logSerializeEvent(logitem itemNum, BYTE opt1, BYTE opt2, BYTE opt3, BYTE opt4, unsigned short short1, const char *words, BYTE *out) {
  int off = 0; /* Bytes written so far */
  unsigned short wordsLen; /* Safe length for words data */

  switch (itemNum) {
  case log_BaseSetOwner:
    out[off++] = log_BaseSetOwner;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    break;
  case log_BaseSetStock:
    out[off++] = log_BaseSetStock;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    break;
  case log_PlayerJoined:
    out[off++] = log_PlayerJoined;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    out[off++] = (BYTE) short1;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_PlayerQuit:
    out[off++] = log_PlayerQuit;
    out[off++] = opt1;
    break;
  case log_LostMan:
    out[off++] = log_LostMan;
    out[off++] = opt1;
    break;
  case log_MapChange:
    out[off++] = log_MapChange;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    break;
  case log_ChangeName:
    out[off++] = log_ChangeName;
    out[off++] = opt1;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_AllyRequest:
    out[off++] = log_AllyRequest;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  case log_AllyAccept:
    out[off++] = log_AllyAccept;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  case log_AllyLeave:
    out[off++] = log_AllyLeave;
    out[off++] = opt1;
    break;
  case log_PillSetOwner:
    out[off++] = log_PillSetOwner;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    break;
  case log_PillSetPlace:
    out[off++] = log_PillSetPlace;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    break;
  case log_PillSetHealth:
    /* The index and the armour in a byte each: armour outgrew a nibble.
       This is what LOG_VERSION 3 says about a file — up to version 2 the
       pair shared one byte, so a reader has to take the version's word
       for the length rather than this writer's. */
    out[off++] = log_PillSetHealth;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  case log_PillSetInTank:
    out[off++] = log_PillSetInTank;
    out[off++] = opt1;
    break;
  case log_SoundBuild:
  case log_SoundFarm:
  case log_SoundShoot:
  case log_SoundHitWall:
  case log_SoundHitTank:
  case log_SoundHitTree:
  case log_SoundMineLay:
  case log_SoundMineExplode:
  case log_SoundExplosion:
  case log_SoundBigExplosion:
  case log_SoundManDie:
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  case log_PlayerLocation:
  case log_TankSetStock:
    /* Five bytes either way: position (player, mx, my, pixel nibbles, dir/boat
       nibbles) or stocks (player, shells, mines, armour, trees). */
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    out[off++] = (BYTE) short1;
    break;
  case log_Shell:
  case log_LgmLocation:
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    break;
  case log_KillPlayer:
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  case log_MessagePlayers:
    out[off++] = log_MessagePlayers;
    out[off++] = opt1;
    out[off++] = opt2;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_MessageAll:
    out[off++] = log_MessageAll;
    out[off++] = opt1;
    //FIXTHIS
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_MessageServer:
    out[off++] = log_MessageServer;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_PlayerRejoin:
    out[off++] = log_PlayerRejoin;
    out[off++] = opt1;
    break;
  case log_PlayerLeaving:
    out[off++] = log_PlayerLeaving;
    out[off++] = opt1;
    break;
  case log_PlayerDied:
    out[off++] = log_PlayerDied;
    out[off++] = opt1;
    break;
  case log_LobbyEnter:
  case log_LobbyExit:
    out[off++] = itemNum;
    break;
  case log_PlayerReady:
  case log_PlayerUnready:
  case log_MapSkipVote:
    /* event code + player number */
    out[off++] = itemNum;
    out[off++] = opt1;
    break;
  case log_TeamSet:
    /* event code + player number + team number */
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  case log_CountdownStart:
  case log_CountdownCancel:
  case log_BalanceApplied:
    /* event code only, no payload */
    out[off++] = itemNum;
    break;
  case log_MapSkipApplied:
  case log_MapName:
    /* event code + pascal string map name */
    out[off++] = itemNum;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_GameSettings:
    /* event code + length-prefixed settings blob. The blob is binary, not
       text: it carries 0x00 bytes, and only the leading length byte decides
       how much is copied. */
    out[off++] = itemNum;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_GameVoteStart:
    /* event code + kind + initiator player + team (0 = global) */
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    break;
  case log_GameVoteCast:
    /* event code + kind + player + voteYes (0/1) */
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    break;
  case log_GameVoteEnd:
    /* event code + kind + result (0=failed,1=passed) */
    out[off++] = itemNum;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  case log_SpectatorJoined:
    /* spectator slot + country[0] + country[1] + wbnFlags + reserved
       + pascal-string viewer name. Mirrors log_PlayerJoined's shape. */
    out[off++] = log_SpectatorJoined;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    out[off++] = (BYTE) short1;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_SpectatorLeft:
    /* spectator slot + pascal-string viewer name so the leaver is named
       unambiguously even after the slot is reused. */
    out[off++] = log_SpectatorLeft;
    out[off++] = opt1;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_Ping:
    /* sender + kind + worldX (big-endian u16) + worldY (big-endian u16).
       The two coordinate halves ride opt3/opt4 and short1 respectively, so
       the ping lands in the replay at the same sub-tile point the sender
       clicked rather than snapped to a map square. */
    out[off++] = log_Ping;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    out[off++] = (BYTE)((short1 >> 8) & 0xFF);
    out[off++] = (BYTE)(short1 & 0xFF);
    break;
  case log_SpectatorChat:
    /* A spectator's lobby chat line: sender spectator slot + pascal-string
       message, the same shape as log_MessageAll. */
    out[off++] = log_SpectatorChat;
    out[off++] = opt1;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_TankSetModifiers:
    /* player + a length-prefixed blob of the six modifier bytes (eight when
       the speed is past a byte; see docs/replay-format.md). The six do not
       fit the four opt bytes and the short, so they travel as a binary
       pascal blob the way log_GameSettings carries its settings. */
    out[off++] = log_TankSetModifiers;
    out[off++] = opt1;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_EntityChange:
    /* kind + index + on-the-map flag + a length-prefixed copy of the item's
       map record. The record is six bytes for a pillbox or a base and three
       for a start, so it travels as a binary pascal blob rather than padded
       to one size; the leading length byte decides how much is copied, the
       way log_GameSettings carries its settings. */
    out[off++] = log_EntityChange;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_EntityMasks:
    /* Three 16-bit masks, big-endian, one per list: bit i set means index i,
       counting from zero, holds an item that is on the map. Six bytes, which
       is exactly the four opt bytes and the short, so there is no pascal blob
       here. Same three masks CTRL_ENTITY_SYNC carries to a live client. */
    out[off++] = log_EntityMasks;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    out[off++] = (BYTE)((short1 >> 8) & 0xFF);
    out[off++] = (BYTE)(short1 & 0xFF);
    break;
  case log_ServerText:
    /* The destination the line was published with, then the line: destTeam
       (0 = everyone), destPlayer (0xFF = everyone), pascal text. Both bytes
       are recorded because the viewer has no other way to know a line went to
       one team or one player rather than to the whole game. */
    out[off++] = log_ServerText;
    out[off++] = opt1;
    out[off++] = opt2;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_GameTimeSet:
    /* The round's game time after the change, as a big-endian int32 of ticks
       across the four opt bytes. The settings blob states the length once at
       the head of a round and never restates it, so this is the only thing
       that tells a replay the round's clock moved. */
    out[off++] = log_GameTimeSet;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    break;
  case log_RuleSet:
    /* Which rule changed, as a big-endian u16 index into the simulation's
       rules table, then the value the field ended up holding as a
       length-prefixed blob of eight bytes. The value travels as a blob
       because it does not fit the four opt bytes, the way
       log_TankSetModifiers carries its six; its layout is in
       docs/replay-format.md. */
    out[off++] = log_RuleSet;
    out[off++] = (BYTE)((short1 >> 8) & 0xFF);
    out[off++] = (BYTE)(short1 & 0xFF);
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_ScnPanel:
    /* One panel's display list: the panel id, the two destination bytes, then
       the list's own length as a big-endian u16 and that many bytes. The
       length is two bytes rather than a pascal string's one because a list
       runs to SCN_PANEL_MAX, well past what one byte counts. The bytes are
       the primitives scenario_panel.h describes; nothing here reads them. */
    out[off++] = log_ScnPanel;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    wordsLen = short1;
    if (wordsLen > SCN_PANEL_MAX) {
      /* The arm refuses a longer list, so this only states the bound the
         buffer above was sized for. */
      wordsLen = SCN_PANEL_MAX;
    }
    out[off++] = (BYTE)((wordsLen >> 8) & 0xFF);
    out[off++] = (BYTE)(wordsLen & 0xFF);
    if (wordsLen > 0) {
      memcpy(out + off, words, wordsLen);
      off += wordsLen;
    }
    break;
  case log_ScnScore:
    /* Whose score it is and what it now reads: the kind and the target, then
       the score as a big-endian int32 across opt3, opt4 and the short, and
       the label as a pascal string. The int32 is spread over three arguments
       because the two opt bytes ahead of it are already spoken for. */
    out[off++] = log_ScnScore;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    out[off++] = (BYTE)((short1 >> 8) & 0xFF);
    out[off++] = (BYTE)(short1 & 0xFF);
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_ScnAnnounce:
    /* The destination the line was put up for, how long it stays up as a
       big-endian u16 of ticks, then the line. An empty line is the clear. */
    out[off++] = log_ScnAnnounce;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = (BYTE)((short1 >> 8) & 0xFF);
    out[off++] = (BYTE)(short1 & 0xFF);
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    /* Where on the view the line goes. opt3 non-zero says the script gave
       a position, and its two bytes (across, then down) follow the pascal
       string in words. They follow the text only then, so a line with no
       position is recorded byte for byte as it was before positions
       existed, and a viewer that predates them skips the two bytes by the
       framed length. */
    if (opt3 != 0) {
      out[off++] = (BYTE)words[wordsLen];
      out[off++] = (BYTE)words[wordsLen + 1];
    }
    break;
  case log_ScnStatus:
    /* The destination, the countdown's end tick as a big-endian u32 across
       opt3, opt4 and the short (0xFFFFFFFF = no countdown), then the line.
       An empty line is the clear. */
    out[off++] = log_ScnStatus;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    out[off++] = (BYTE)((short1 >> 8) & 0xFF);
    out[off++] = (BYTE)(short1 & 0xFF);
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_ScnMarker:
    /* The marker's id, its kind and the destination, then x, y, slot and
       colour as a four-byte blob. The four travel as a blob rather than as
       more opt bytes because the four opt bytes are already spent, the way
       log_TankSetModifiers carries its six. */
    out[off++] = log_ScnMarker;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_ScnHint:
    /* Which bot was ordered, and the verb the order led with. The rest of
       the hint's pairs are a contract between the script and the brain it
       was written for; nothing outside that brain can read them, so what
       goes down is what a replay can say: this seat was given this order. */
    out[off++] = log_ScnHint;
    out[off++] = opt1;
    wordsLen = (unsigned short)((BYTE)words[0]) + 1;
    memcpy(out + off, words, wordsLen);
    off += wordsLen;
    break;
  case log_ServerTick:
    /* The server's game tick for the entry this record sits in, as a
       big-endian u32 across the four opt bytes, the way log_GameTimeSet
       carries its int32. A viewer counts playback in entries and a scenario
       counts in these ticks, and nothing else in the recording ties the two
       together. */
    out[off++] = log_ServerTick;
    out[off++] = opt1;
    out[off++] = opt2;
    out[off++] = opt3;
    out[off++] = opt4;
    break;
  case log_VoiceEveryone:
    /* Who the round's voice goes to: 1 for every player, 0 for the talker's
       allies alone. The clients are told by CTRL_VOICE_EVERYONE and say so
       in their own language; this is how a replay says it too. */
    out[off++] = log_VoiceEveryone;
    out[off++] = opt1;
    break;
  case log_PlayerLag:
    /* One player's lag: the player, the round-trip time in ms as a big-endian
       u16 and the rewind computed from that player's last input, which a
       shell fired then would use, in 20 ms log entries. A reader takes the bytes it knows and skips the rest by
       the framed length, so later fields can follow these four. */
    out[off++] = log_PlayerLag;
    out[off++] = opt1;
    out[off++] = (BYTE)((short1 >> 8) & 0xFF);
    out[off++] = (BYTE)(short1 & 0xFF);
    out[off++] = opt2;
    break;
  case log_OverrunStats:
    /* The server's timing and the bots' overruns: short1 bytes that
       overrunRecordEncode wrote (overrun_record.h), copied as they are. The
       framed length is the only length the record has, so a reader that does
       not know it skips it. Layout in docs/replay-format.md. */
    out[off++] = log_OverrunStats;
    wordsLen = short1;
    if (wordsLen > OVERRUN_RECORD_MAX_BYTES) {
      wordsLen = OVERRUN_RECORD_MAX_BYTES;
    }
    if (wordsLen > 0 && words != NULL) {
      memcpy(out + off, words, wordsLen);
      off += wordsLen;
    }
    break;
  case log_BotHostData:
    /* One bot placement record: short1 bytes that botHostRecordEncode
       wrote (bothost_record.h), copied as they are. A reader that does not
       know the record skips it by the framed length. */
    out[off++] = log_BotHostData;
    wordsLen = short1;
    if (wordsLen > BOTHOST_RECORD_MAX_BYTES) {
      wordsLen = BOTHOST_RECORD_MAX_BYTES;
    }
    if (wordsLen > 0 && words != NULL) {
      memcpy(out + off, words, wordsLen);
      off += wordsLen;
    }
    break;
  case log_BuilderCheck:
    /* What the server tested when a shell's blast came near a builder:
       short1 bytes that builderCheckRecordEncode wrote
       (builder_check_record.h), copied as they are. As for
       log_OverrunStats, the framed length is the only length, so a reader
       that does not know it skips it. Layout in docs/replay-format.md. */
    out[off++] = log_BuilderCheck;
    wordsLen = short1;
    if (wordsLen > BUILDER_CHECK_RECORD_BYTES) {
      wordsLen = BUILDER_CHECK_RECORD_BYTES;
    }
    if (wordsLen > 0 && words != NULL) {
      memcpy(out + off, words, wordsLen);
      off += wordsLen;
    }
    break;
  case log_SlowTick:
    /* One slow server frame: short1 bytes that slowTickRecordEncode wrote
       (slow_tick_record.h), copied as they are, the way log_OverrunStats
       is. A reader that does not know it skips it by the framed length.
       Layout in docs/replay-format.md. */
    out[off++] = log_SlowTick;
    wordsLen = short1;
    if (wordsLen > SLOW_TICK_RECORD_BYTES) {
      wordsLen = SLOW_TICK_RECORD_BYTES;
    }
    if (wordsLen > 0 && words != NULL) {
      memcpy(out + off, words, wordsLen);
      off += wordsLen;
    }
    break;
  case log_Pause:
  case log_Resume:
    /* A pause that began or ended: short1 bytes that pauseRecordEncodePause
       or pauseRecordEncodeResume wrote (pause_record.h), copied as they are,
       the way log_SlowTick is. A reader that does not know them skips them by
       the framed length. Layout in docs/replay-format.md. */
    out[off++] = (BYTE) itemNum;
    wordsLen = short1;
    if (wordsLen > (itemNum == log_Pause ? PAUSE_RECORD_BYTES : RESUME_RECORD_BYTES)) {
      wordsLen = (itemNum == log_Pause ? PAUSE_RECORD_BYTES : RESUME_RECORD_BYTES);
    }
    if (wordsLen > 0 && words != NULL) {
      memcpy(out + off, words, wordsLen);
      off += wordsLen;
    }
    break;
  case log_PlayerAccount:
    /* event code + player number + account flags */
    out[off++] = log_PlayerAccount;
    out[off++] = opt1;
    out[off++] = opt2;
    break;
  default:
    return 0;
  }
  /* Frame the [type][payload] the switch produced as [type][u16 BE len]
     [payload] by shifting the payload right two bytes and inserting the
     big-endian payload length after the type byte. */
  {
    int payloadLen = off - 1; /* bytes after the type byte */
    memmove(out + 3, out + 1, (size_t)payloadLen);
    out[1] = (BYTE)((payloadLen >> 8) & 0xFF);
    out[2] = (BYTE)(payloadLen & 0xFF);
    return off + 2;
  }
}

/*********************************************************
*NAME:          logCheckTankStockSame
*PURPOSE:
* Checks whether a tank's four stock values are the same as the last ones
* written for it, updating the cache when they are not. The per-tick emit
* pass offers a record for every connected tank, so this is what keeps
* log_TankSetStock down to one record per tank per change.
*
*ARGUMENTS:
* playerNum - Player number to check
* shells    - Tank shells
* mines     - Tank mines
* armour    - Tank armour
* trees     - Tank trees
*********************************************************/
static bool logCheckTankStockSame(BYTE playerNum, BYTE shells, BYTE mines, BYTE armour, BYTE trees) {
  if (playerNum >= MAX_TANKS) {
    return FALSE;
  }
  if (logCheckTankStocks[playerNum].shells != shells ||
      logCheckTankStocks[playerNum].mines != mines ||
      logCheckTankStocks[playerNum].armour != armour ||
      logCheckTankStocks[playerNum].trees != trees) {
    logCheckTankStocks[playerNum].shells = shells;
    logCheckTankStocks[playerNum].mines = mines;
    logCheckTankStocks[playerNum].armour = armour;
    logCheckTankStocks[playerNum].trees = trees;
    return FALSE;
  }
  return TRUE;
}

/*********************************************************
*NAME:          logAddEvent
*AUTHOR:        John Morrison
*CREATION DATE: 5/5/01
*LAST MODIFIED: 5/5/01
*PURPOSE:
* Adds a event to be logged
*
*ARGUMENTS:
*  itemNum - Item number to add
*  opt1    - Option argument 1
*  opt2    - Option argument 2
*  opt3    - Option argument 3
*  opt4    - Option argument 4
*  short1  - Short optional argument
*  words   - Char* optional argument
*********************************************************/
void logAddEvent(logitem itemNum, BYTE opt1, BYTE opt2, BYTE opt3, BYTE opt4, unsigned short short1, char *words) {
  if (logOwnerThread != 0 && SDL_GetCurrentThreadID() != logOwnerThread) {
    return;
  }
  logAppendEvent(itemNum, opt1, opt2, opt3, opt4, short1, words);
}

/* See log.h. The same append as logAddEvent, without the owner-thread test:
   the caller holds the threads mutex, which the tick holds for all of its log
   work, so no other writer runs while it does (the reasoning logStop relies on
   for its stop hook). */
void logAddEventHoldingThreadsMutex(logitem itemNum, BYTE opt1, BYTE opt2, BYTE opt3, BYTE opt4, unsigned short short1, char *words) {
  logAppendEvent(itemNum, opt1, opt2, opt3, opt4, short1, words);
}

/* The work of logAddEvent and logAddEventHoldingThreadsMutex once the caller
   may write: the lobby filter, the .wbv buffer and the spectator stream. */
static void logAppendEvent(logitem itemNum, BYTE opt1, BYTE opt2, BYTE opt3, BYTE opt4, unsigned short short1, char *words) {
  BYTE event[LOG_EVENT_MAX_BYTES]; /* Plaintext event: type + u16 len + the widest payload any record writes */
  int eventLen; /* Bytes the serializer produced */
  int count;
  bool wbvActive; /* Is a .wbv log buffer the destination this call */
  bool toBacklog = FALSE; /* Does the record wait behind a full logMem */

  if (logLobbyMode == TRUE && logitemMutatesWorld(itemNum) == TRUE) {
    return;
  }
  /* Record the event once into the .wbv buffer and/or the spectator ring. The
     change-gating (logCheckTankSame) and serialize run a single time and feed
     both, so a registered ring needs no .wbv log and a location event is never
     double-counted. The .wbv byte stream is unchanged: every step that touches
     logMem / logNumEvents / logKey stays guarded on wbvActive in the original
     order, so an inactive ring leaves the .wbv path identical. */
  wbvActive = (logIsRunning == TRUE && logMem != NULL);
  if (wbvActive == FALSE && logSpectatorRing == NULL) {
    return;
  }
  if (wbvActive == FALSE && itemNum == log_PlayerAccount) {
    return;
  }
  /* A player who goes may have been signed in since the last tick, so their
     flags are written ahead of the record that ends their stay. */
  if (wbvActive == TRUE && logSsim != NULL &&
      (itemNum == log_PlayerLeaving || itemNum == log_PlayerQuit)) {
    logOfferAccount(opt1);
  }
  /* Bounds check applies only to the .wbv buffer (the ring has its own bound
     below). When logMem is full, or records already wait behind it, the
     record goes behind them in logBacklog (see there). Room is made before
     anything else happens, so a record the store has no room for is dropped
     with no side effect, as a record that did not fit logMem was dropped
     before. Max single event is LOG_EVENT_MAX_BYTES. */
  if (wbvActive == TRUE &&
      (logMemSize + LOG_EVENT_MAX_BYTES >= LOG_MEMORY_BUFFER_SIZE ||
       logBacklogLen > 0)) {
    if (logBacklogReserve(LOG_EVENT_MAX_BYTES) == FALSE) {
      logBacklogNoteDrop();
      return;
    }
    toBacklog = TRUE;
  }
  /* log_PlayerLocation only emits when the tank state changed; logCheckTankSame
     updates its cached state as a side effect. When unchanged, emit nothing:
     no bytes, no event count change, no key rotation. */
  if (itemNum == log_PlayerLocation &&
      logCheckTankSame(opt1, opt2, opt3, opt4, (BYTE) short1) == TRUE) {
    return;
  }
  /* Same rule for the tank's stocks: the tick pass offers one for every
     connected tank, and only a change is worth a record. */
  if (itemNum == log_TankSetStock &&
      logCheckTankStockSame(opt1, opt2, opt3, opt4, (BYTE) short1) == TRUE) {
    return;
  }
  /* And for a player's account flags. A join or a quit starts the seat
     again, so the next player there gets a record even when the flags are
     the same and both came between two ticks. */
  if (opt1 < MAX_TANKS) {
    if (itemNum == log_PlayerAccount) {
      if (logCheckAccounts[opt1] == opt2) {
        return;
      }
      logCheckAccounts[opt1] = opt2;
    } else if (itemNum == log_PlayerJoined || itemNum == log_PlayerQuit) {
      logCheckAccounts[opt1] = LOG_ACCOUNT_UNWRITTEN;
    }
  }
  eventLen = logSerializeEvent(itemNum, opt1, opt2, opt3, opt4, short1, words, event);
  if (eventLen <= 0) {
    /* Unknown event type: emit nothing, no count change, no key rotation. */
    return;
  }
  if (wbvActive == TRUE) {
    if (toBacklog == TRUE) {
      /* Behind the records already waiting; logBacklogRefill counts it into
         an entry when it moves it into logMem. */
      memcpy(logBacklog + logBacklogHead + logBacklogLen, event, (size_t) eventLen);
      logBacklogLen += (size_t) eventLen;
    } else {
      /* Append the event's plaintext bytes to logMem. */
      for (count = 0; count < eventLen; count++) {
        *(logMem+logMemSize) = event[count];
        logMemSize++;
      }
      logNumEvents++;
    }
    logKey = itemNum;
  }
  /* Feed the same plaintext to the spectator ring's per-tick accumulator, so the
     tap inherits this function's emit decisions and lobby gating. A
     log_BuilderCheck, a log_SlowTick and a log_PlayerAccount are for the .wbv
     only: they are not sent to spectators, so the network traffic stays as it
     was. */
  if (logSpectatorRing != NULL && itemNum != log_BuilderCheck &&
      itemNum != log_SlowTick && itemNum != log_PlayerAccount &&
      logSpectatorAccLen + eventLen <= (int)sizeof(logSpectatorAcc)) {
    memcpy(logSpectatorAcc + logSpectatorAccLen, event, (size_t)eventLen);
    logSpectatorAccLen += eventLen;
  }
}

/*********************************************************
*NAME:          logAddMapName
*PURPOSE:
* Adds a log_MapName event naming the map the sim holds
* now. See log.h.
*
*ARGUMENTS:
* ssim - ServerSim whose map name is recorded
*********************************************************/
void logAddMapName(ServerSim *ssim) {
  char pstr[256]; /* Pascal form: length byte then the name */
  const char *name;
  size_t nameLen;

  if (ssim == NULL) {
    return;
  }
  name = serverSimGetMapName(ssim);
  if (name == NULL) {
    return;
  }
  nameLen = strlen(name);
  if (nameLen > 255) {
    nameLen = 255;
  }
  pstr[0] = (char) nameLen;
  memcpy(pstr + 1, name, nameLen);
  logAddEvent(log_MapName, 0, 0, 0, 0, 0, pstr);
}

/*********************************************************
*NAME:          logDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 5/5/01
*LAST MODIFIED: 5/5/01
*PURPOSE:
* Shuts down the log subsystem
*
*ARGUMENTS:
*  
*********************************************************/
void logDestroy() {
  logStop();
  logIsRunning = FALSE;
  logFile = NULL;  
  if (logMem != NULL) {
    free(logMem);
    logMem = NULL;
  }
}

int writeData(BYTE *data, int len, BYTE key) {
  /* Plaintext stream (v2): no XOR. key is retained in the signature so the
     existing call sites need no churn; it is intentionally unused. */
  (void) key;
  return zipWriteInFileInZip(logFile, data, len);
}

/*********************************************************
*NAME:          logSerializeSnapshotBody
*AUTHOR:        John Morrison
*PURPOSE:
* Writes the snapshot body (everything the recorder emits after the
* LOG_EVENT_SNAPSHOT marker, starting at startDelay) as plaintext into out,
* returning the number of bytes written, or -1 if cap is too small. The bytes,
* their order and their lengths match exactly what logWriteSnapshot feeds
* writeData before the XOR; logWriteSnapshot re-applies the XOR and the zip
* write as a post-step.
*
*ARGUMENTS:
* ssim - ServerSim (contains GameSim plus server-specific fields)
* out  - Destination buffer for the plaintext body
* cap  - Capacity of out in bytes
*********************************************************/
int logSerializeSnapshotBody(ServerSim *ssim, BYTE *out, int cap) {
  GameSim *gs = serverSimGetGameSim(ssim);
  BYTE scratch[512];
  BYTE dataLen;
  int32_t length;
  BYTE count;
  int off = 0;

#define LOG_SNAP_PUT(src, n)                                                   \
  do {                                                                         \
    if (off + (int)(n) > cap) return -1;                                       \
    memcpy(out + off, (src), (size_t)(n));                                     \
    off += (int)(n);                                                           \
  } while (0)

  /* Start delay and time left */
  length = htonl(serverSimGetStartDelay(ssim));
  LOG_SNAP_PUT(&length, sizeof(int32_t));
  length = htonl(serverSimGetGameLength(ssim));
  LOG_SNAP_PUT(&length, sizeof(int32_t));

  if (logLobbyMode == TRUE) {
    /* Lobby snapshot — empty world: count=0 pill/base/start blocks, a single
     * all-deep-sea terminator run, and a "not in use" stub per player slot. */
    BYTE block[2];
    BYTE terminator[4];
    BYTE stub[3];

    block[0] = 1;
    block[1] = 0;
    LOG_SNAP_PUT(block, 2); /* pills */
    LOG_SNAP_PUT(block, 2); /* bases */
    LOG_SNAP_PUT(block, 2); /* starts */

    terminator[0] = 4;
    terminator[1] = 0xFF;
    terminator[2] = 0xFF;
    terminator[3] = 0xFF;
    LOG_SNAP_PUT(terminator, 4);

    for (count = 0; count < MAX_TANKS; count++) {
      stub[0] = 2; /* dataLen */
      stub[1] = count;
      stub[2] = FALSE;
      LOG_SNAP_PUT(stub, 3);
    }
  } else {
    bmapRun run;
    BYTE xPos;
    BYTE yPos;
    int len;

    /* Pill locations */
    dataLen = pillsGetPillNetData(&gs->pb, scratch);
    LOG_SNAP_PUT(&dataLen, 1);
    LOG_SNAP_PUT(scratch, dataLen);

    /* Base locations */
    dataLen = basesGetBaseNetData(&gs->bs, scratch);
    LOG_SNAP_PUT(&dataLen, 1);
    LOG_SNAP_PUT(scratch, dataLen);

    /* Start locations */
    dataLen = startsGetStartNetData(&gs->ss, scratch);
    LOG_SNAP_PUT(&dataLen, 1);
    LOG_SNAP_PUT(scratch, dataLen);

    /* The map itself, as RLE runs */
    xPos = 0;
    yPos = 0;
    while (yPos < 0xFF) {
      len = mapPrepareRun(&gs->mp, &run, &xPos, &yPos);
      LOG_SNAP_PUT(&run, len);
    }

    /* Each player */
    for (count = 0; count < MAX_TANKS; count++) {
      playersPrepareLogSnapshotForPlayer(gs, &gs->plyrs, count, scratch, &dataLen);
      LOG_SNAP_PUT(&dataLen, 1);
      LOG_SNAP_PUT(scratch, dataLen);
    }
  }

#undef LOG_SNAP_PUT
  return off;
}

/*********************************************************
*NAME:          logWriteEntityMasks
*AUTHOR:        John Morrison
*PURPOSE:
* Writes the log_EntityMasks record that belongs after a snapshot, as a
* LOG_EVENT block holding that one event. The snapshot body carries a count
* and a record for every pillbox, base and start but has nowhere to say which
* of them are on the map — the live flags sit past each list's wire region —
* so a reader that started at this snapshot would put every item back. The
* masks are what CTRL_ENTITY_SYNC tells a live client for the same reason,
* and serverSimFillEntitySyncEvent builds them here too, so the rule cannot
* drift between the two.
*
* That function reports false when every index within every count is on the
* map, which is what loading a map produces and what a reader's own load
* assumes, so nothing is written and a round that never takes an item off the
* map records not one extra byte.
*
* Written with writeData rather than queued through logAddEvent: the opening
* snapshot is written from logStart before logIsRunning is set, and
* logAddEvent drops everything until then. Writing the bytes here also keeps
* the record out of logLobbyMode's reach, which matters because the snapshot
* this follows is the one a round opens with.
*
*ARGUMENTS:
* ssim - ServerSim (contains GameSim plus server-specific fields)
*********************************************************/
static bool logWriteEntityMasks(ServerSim *ssim) {
  ControlEvent evt;
  BYTE block[2];
  BYTE event[LOG_EVENT_MAX_BYTES];
  int eventLen;

  if (ssim == NULL) {
    return TRUE;
  }
  if (!serverSimFillEntitySyncEvent(ssim, &evt)) {
    return TRUE;
  }

  eventLen = logSerializeEvent(log_EntityMasks,
                               (BYTE)((evt.u.entitySync.pills >> 8) & 0xFF),
                               (BYTE)(evt.u.entitySync.pills & 0xFF),
                               (BYTE)((evt.u.entitySync.bases >> 8) & 0xFF),
                               (BYTE)(evt.u.entitySync.bases & 0xFF),
                               evt.u.entitySync.starts, NULL, event);
  if (eventLen <= 0) {
    return TRUE;
  }

  /* One event in this block, framed the way logWriteEvents frames a queued
     one. */
  block[0] = LOG_EVENT;
  block[1] = 1;
  if (writeData(block, 2, logOldKey) != Z_OK) {
    return FALSE;
  }
  if (writeData(event, eventLen, logOldKey) != Z_OK) {
    return FALSE;
  }
  /* The key rotation a queued event would have left behind. Inert on a v2
     stream, which is plaintext, and kept so the two paths agree. */
  logKey = log_EntityMasks;
  logOldKey = logKey;
  return TRUE;
}

/*********************************************************
*NAME:          logWriteSnapshot
*AUTHOR:        John Morrison
*CREATION DATE: 25/07/04
*LAST MODIFIED: 25/07/04
*PURPOSE:
* ssim  - ServerSim (contains GameSim plus server-specific fields)
* check - Whether to check if running or not
*********************************************************/
bool logWriteSnapshot(ServerSim *ssim, bool check) {
  bool returnValue = TRUE; /* Value to return */
  BYTE data[512];
  int ret;

  if (logIsRunning == FALSE && check == TRUE) {
    return TRUE;
  }

  
//  printf("snapshotting %d - ", logOldKey);

  /* A snapshot is the world as it is now, so every record added before it
     has to be in the file ahead of it. Records still waiting behind logMem
     after a long pause are written here in entries of their own; the last of
     them is written by the flush below. serverSimLogTick does not ask for its
     periodic snapshot while records wait (logHasBacklog), so this is only
     for the other callers, the snapshot that starts a game among them, and
     costs those entries' 20 ms steps in a reader only then. */
  while (logBacklogLen > 0 && logNumEvents > 0) {
    logWriteEmpty();
    logWriteEvents(logOldKey);
    logOldKey = logKey;
  }

  if (logNumEvents > 0) {
    logWriteEvents(logOldKey);
    /* logWriteEvents flushes the queued events but leaves logOldKey
     * stale at the pre-tick value, while logKey has advanced to the
     * last event's code. The reader's blockKey after a LOG_EVENT block
     * equals that last event code, so without re-syncing here the
     * snapshot marker we write next would be XOR'd with the wrong key
     * and the whole stream desyncs. The empty branch below gets this
     * for free via logWriteEmpty's own logOldKey = logKey tail. */
    logOldKey = logKey;
  } else {
    logWriteEmpty();
    if (logLastEmpty == TRUE) {
      return TRUE;
    }
    logLastEmpty = TRUE;
  }

  data[0] = LOG_EVENT_SNAPSHOT;
  ret = writeData(data, 1, logOldKey);
  if (ret != Z_OK) {
    returnValue = FALSE;
  } else {
    logSnapshotWritten = TRUE;
  }

  /* Serialize the snapshot body as plaintext, then emit it with a single
   * writeData so it is XOR'd with logOldKey and zip-written in one pass. The
   * body uses the same key throughout, so concatenating the sections produces
   * the same on-disk bytes the per-section writes did. */
  if (returnValue == TRUE) {
    BYTE *body = (BYTE *) malloc(LOG_SNAPSHOT_BODY_MAX);
    if (body == NULL) {
      returnValue = FALSE;
    } else {
      int bodyLen = logSerializeSnapshotBody(ssim, body, LOG_SNAPSHOT_BODY_MAX);
      if (bodyLen < 0) {
        returnValue = FALSE;
      } else {
        ret = writeData(body, bodyLen, logOldKey);
        if (ret != Z_OK) {
          returnValue = FALSE;
        }
      }
      free(body);
    }
  }
  logOldKey = logKey;

  /* The part of the world the body has no room for: which items are on the
     map. Written after it, so a reader that starts here has the records from
     the snapshot and the flags from this. */
  if (returnValue == TRUE) {
    returnValue = logWriteEntityMasks(ssim);
  }

  return returnValue;
}

/*********************************************************
*NAME:          logStart
*AUTHOR:        John Morrison
*CREATION DATE: 05/05/01
*LAST MODIFIED: 25/07/04
*PURPOSE:
* Starts logging. Return success
*
*ARGUMENTS:
* fileName    - FileName and path of the file to open
* ssim        - ServerSim (contains GameSim plus server-specific fields)
* ai          - Games AI type
* maxPlayers  - Maximum number of players allowed in the
*                game
* usePassword - Is the game password protected
*********************************************************/
bool logStart(char *fileName, ServerSim *ssim, BYTE ai, BYTE maxPlayers, bool usePassword) {
  bool returnValue; /* Value to return */
  int ret;            /* Function return value */
  zip_fileinfo zi;
  BYTE data[512];
  int32_t start;
  unsigned short port;
  BYTE count;

  returnValue = TRUE;
  logStop(); /* Stop the current log if it is running */
  logSsim = ssim; /* sim whose attribution track logStop serializes at round end */
  logLastEmpty = FALSE;
  /* Reset owner-thread capture so the next logWriteTick re-pins it.
   * Necessary across round boundaries: handleLobbyEnter for a new round
   * calls logStart on whichever thread published CTRL_GAME_PHASE_LOBBY
   * (timer thread), so the previous round's owner would still be the
   * timer thread and the check would pass — but clearing it lets the
   * capture stay correctly scoped per-log. */
  logOwnerThread = 0;

  count = 0;
  while (count < MAX_TANKS) {
    logCheckTanks.item[count].mx = 0;
    logCheckTanks.item[count].my = 0;
    logCheckTanks.item[count].pxy = 0;
    logCheckTanks.item[count].opt = 0;
    logCheckTankStocks[count].shells = 0;
    logCheckTankStocks[count].mines = 0;
    logCheckTankStocks[count].armour = 0;
    logCheckTankStocks[count].trees = 0;
    logCheckAccounts[count] = LOG_ACCOUNT_UNWRITTEN;
    count++;
  }


  logMemSize = 0;
  logNumEvents = 0;
  logFile = zipOpen(fileName, 0);
  
  zi.tmz_date.tm_sec = zi.tmz_date.tm_min = zi.tmz_date.tm_hour =
  zi.tmz_date.tm_mday = zi.tmz_date.tm_mon = zi.tmz_date.tm_year = 0;
  zi.dosDate = 0;
  zi.internal_fa = 0;
  zi.external_fa = 0;

  
  if (logFile == NULL) {
    returnValue = FALSE;
    ret = Z_OK;
  } else {
    ret = zipOpenNewFileInZip(logFile, "log.dat", &zi, NULL, 0, NULL, 0, "", Z_DEFLATED, Z_DEFAULT_COMPRESSION);
  }

  if (ret != Z_OK) {
    returnValue = FALSE;
  } else {
    strcpy((char *)data, LOG_HEADER);
    ret = zipWriteInFileInZip(logFile, data, (unsigned int) strlen((char *)data));
    if (ret != Z_OK) {
      returnValue = FALSE;
    }
  }

  
  /* Write log version */
  if (returnValue == TRUE) {
    data[0] = LOG_VERSION;
    ret = zipWriteInFileInZip(logFile, data, 1);
    if (ret != Z_OK) {
      returnValue = FALSE;
    }
  }

  /* Write Map Name */
  if (returnValue == TRUE) {
    strcpy((char *)(data+1), serverSimGetMapName(ssim));
    data[0] = (BYTE) strlen((char *)(data+1));
    ret = zipWriteInFileInZip(logFile, data, data[0]+1);
    if (ret != Z_OK) {
      returnValue = FALSE;
    }
  }

  /* Write Game Type, Allow mines, AI type, password */
  if (returnValue == TRUE) {
    data[0] = gameTypeGet(&serverSimGetGameSim(ssim)->game);
    data[1] = minesGetAllowHiddenMines(&serverSimGetGameSim(ssim)->mns);
    data[2] = ai;
    data[3] = usePassword;
    data[4] = maxPlayers;
    data[5] = BOLO_VERSION_MAJOR;
    data[6] = BOLO_VERSION_MINOR;
    data[7] = BOLO_VERSION_REVISION;
    ret = zipWriteInFileInZip(logFile, data, 8);
    if (ret != Z_OK) {
      returnValue = FALSE;
    }
  }

  /* Write server address and port */
  memset(data, 0, 4);
  port = 0;
  port = htons(port);
  if (returnValue == TRUE) {
    ret = zipWriteInFileInZip(logFile, data, 4);
    if (ret != Z_OK) {
      returnValue = FALSE;
    } else {
      ret = zipWriteInFileInZip(logFile, &port, sizeof(unsigned short));
      if (ret != Z_OK) {
        returnValue = FALSE;
      }
    }
  }

  /* Start time */
  if (returnValue == TRUE) {
    start = htonl((int32_t)serverSimGetTimeCreated(ssim));
    ret = zipWriteInFileInZip(logFile, &start, sizeof(int32_t));
    if (ret != Z_OK) {
      returnValue = FALSE;
    }
  }

  /* Write WBN Key */
  if (returnValue == TRUE) {
    char wbnKey[WINBOLONET_KEY_LEN];
    winboloNetGetServerKey(wbnKey);
    ret = zipWriteInFileInZip(logFile, wbnKey, 32);
    if (ret != Z_OK) {
      returnValue = FALSE;
    }
  }

  logKey = logOldKey = (BYTE) (serverSimGetTimeCreated(ssim) & 0xFF);
  /* Write Snapshot */
  if (returnValue == TRUE) {
    returnValue = logWriteSnapshot(ssim, FALSE);
  }

  if (returnValue == TRUE) {
    logIsRunning = TRUE;
  } else if(logFile != NULL) {
    zipCloseFileInZip(logFile);
    zipClose(logFile, "");
    logFile = NULL;
  }

  return returnValue;
}

/*********************************************************
*NAME:          logCheckTankSame
*AUTHOR:        John Morrison
*CREATION DATE: 24/01/05
*LAST MODIFIED: 24/01/05
*PURPOSE:
* Checks if the tanks position is the same from last
* update.
*
*ARGUMENTS:
* playerNum - Player number to check
* mx        - Tank MX
* my        - Tank MY
* pxy       - Tank PXY
* opt       - Misc tank data
*********************************************************/
bool logCheckTankSame(BYTE playerNum, BYTE mx, BYTE my, BYTE pxy, BYTE opt) {

  if (my == 0) {
    my =0;
  }

  if (playerNum >= MAX_TANKS) {
    return FALSE;
  } else  if (logCheckTanks.item[playerNum].mx != mx || logCheckTanks.item[playerNum].my != my || logCheckTanks.item[playerNum].pxy != pxy || logCheckTanks.item[playerNum].opt != opt) {
    logCheckTanks.item[playerNum].mx = mx;
    logCheckTanks.item[playerNum].my = my;
    logCheckTanks.item[playerNum].pxy = pxy;
    logCheckTanks.item[playerNum].opt = opt;
    return FALSE;
  }
  return TRUE;
}
