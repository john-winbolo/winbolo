/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          UDP Server Bot Host recordings
 *Filename:      udp_server_botrec.c
 *Purpose:
 *  The server side of the Bot Hosts' brain recordings
 *  (-brain-debug). A bot whose brain runs on a Bot Host has
 *  no brain here, so brainrec.btr holds only a hosted marker
 *  for it (brain_record_host.h). The host records the bot
 *  itself, into a folder named like the server's session
 *  block, and sends the finished blocks back:
 *
 *    - each session block that opens or closes is told to
 *      every connected host (CTRL_BOT_HOST_REC OPEN / CLOSE);
 *    - the hosts are asked to UPLOAD only between games: at
 *      game over and back in the lobby. A block that closes
 *      while a game runs (the 15-minute roll) waits for the
 *      game's end. When a game starts, each host is told to
 *      HOLD: an upload still under way stops where it is and
 *      goes on from there at the next UPLOAD. A host from
 *      before HOLD meant "stop" ignores it (or only slows
 *      down) and sends on during the game; that is accepted,
 *      and its merge still waits for the game's end. With a
 *      map rotation, one game follows the next in one tick
 *      and the server is never between games, so such a
 *      server asks for uploads and merges while a game runs
 *      (serverBotRecUploadsNow);
 *    - a host sends each file of a block in
 *      BULK_KIND_REC_CHUNK pieces and then DONE;
 *    - the server stages the files in
 *      debug_sessions/<block>/bothost_<host>_<n>.upload/ (n: the
 *      host's connection number, as two hosts can have one name)
 *      and merges
 *      them into the block (brainRecMergeDir) on a thread, one
 *      merge at a time and only between games (a whole upload
 *      that comes in during a game waits), then ACKs (to the
 *      host's new connection if it joined again meanwhile).
 *      MERGED when every host file was read and the merge was
 *      written (a file that filled no entry is noted, not
 *      sent again); else FAILED
 *      with the reason, and the host sends the block again later.
 *      The host keeps its copy either way, marked uploaded on
 *      MERGED. The uploaded files are kept as they came in
 *      debug_sessions/<block>/bothost_raw/. The pieces of a
 *      block the server does not have (or still records) are
 *      not written: the block is FAILED with a log line. An
 *      upload larger than BOT_HOST_REC_UPLOAD_MAX_BYTES or
 *      BOT_HOST_REC_UPLOAD_MAX_FILES is refused. So is a
 *      connection that wrote more than REC_CONN_MAX_BYTES or
 *      REC_CONN_MAX_FILES since its last upload went to the
 *      merge (a host that switches blocks part way starts a new
 *      upload, but not new totals), and any piece while the disk
 *      has less than REC_DISK_FLOOR_BYTES free.
 *
 *  cleardebug deletes debug_sessions/ except the open block
 *  and has every host delete its recordings of this server:
 *  the hosts connected now at once, the others when they
 *  next connect. Each run has its own id, sent with CLEAR at
 *  each connection; a host acts on each id once, so a
 *  reconnect does not delete blocks recorded after the run.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
/* Lean, so windows.h does not pull the old winsock.h that clashes with
 * the winsock2.h of the transport headers (as in server_lifecycle.c). */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/statvfs.h>
#endif

#include <SDL3/SDL.h>

#include "transport_udp_internal.h"
#include "transport_udp_server_internal.h"
#include "transport_udp.h"
#include "server_sim.h"
#include "control_event.h"
#include "client_sim.h"        /* BOT_HOST_REC_STATE_* */
#include "channel_mux.h"
#include "bulk_transfer.h"
#include "brain_record.h"
#include "brain_record_host.h"
#include "brain_lua_glue.h"     /* brainCoreReleaseLogFiles */
#include "../../gui/sdl3/luabrainshandler.h" /* luaBrainsGetDebugParts */
#include "../../common/wb_log.h"
#include "../threads.h"          /* threadsWaitForMutex, threadsReleaseMutex */
#include "bot_host_guard.h"      /* BotHostRecAsked: the blocks asked for */
#include "machine_id.h"          /* machineRandomBytes */

#define REC_ROOT            "debug_sessions"
/* The largest recording piece a host may send. */
#define REC_PIECE_MAX       (64u * 1024u)
/* Ticks the bytes of a block may come after its DONE (30 s). */
#define REC_DONE_WAIT_TICKS 1500u
/* The most one upload (one host, one block) may write. */
#define REC_UPLOAD_MAX_BYTES BOT_HOST_REC_UPLOAD_MAX_BYTES
#define REC_UPLOAD_MAX_FILES BOT_HOST_REC_UPLOAD_MAX_FILES
/* The most one host connection may write between two uploads that went to
 * the merge: one whole block and one full resend of it. */
#define REC_CONN_MAX_BYTES   (2u * REC_UPLOAD_MAX_BYTES)
#define REC_CONN_MAX_FILES   (2u * REC_UPLOAD_MAX_FILES)
/* No piece is written while the disk has less free than this: the same
 * floor at which the server stops its own recording
 * (BRAINDBG_DISK_FLOOR_BYTES in server_lifecycle.c). */
#define REC_DISK_FLOOR_BYTES (50ull * 1024u * 1024u * 1024u)
/* The free space is checked when a block starts and after each this many
 * bytes. */
#define REC_DISK_CHECK_BYTES (64ull * 1024u * 1024u)
/* Ticks (5 s) after an upload was refused in which pieces of the same block
 * are dropped: they were sent before the host read the answer. The host
 * waits 10 s before it sends the block again (REC_RETRY_MS in
 * bothost_rec.c). */
#define REC_REFUSED_IGNORE_TICKS 250u
/* Ticks (60 s) between games with no piece and no DONE after which an
 * upload is dropped: a host that stopped part way would otherwise keep
 * the block open for ever, and cleardebug waits on it. The host sends the
 * block again later. */
#define REC_IDLE_TICKS 3000u

/* The block open now: its name, its folder and the tick it opened. s_seq
 * rises with each open or close, so each host is told each change once. */
static bool     s_open;
static char     s_block[BOT_HOST_REC_BLOCK_LEN];
static char     s_dir[FILENAME_MAX];
static uint32_t s_startTick;
static uint32_t s_seq;
/* cleardebug runs; each host is told once. */
static uint32_t s_clearGen;
/* The last run's id: random, never 0 and never the run before's, so a
 * host that acted on an earlier run (also one before a restart of this
 * server) clears again; two runs share an id by chance about once in
 * 4 billion. */
static uint32_t s_clearId;
/* The blocks opened to each host (by name and kind): a host may upload
 * only those. */
static BotHostRecAsked s_asked;

/* The merge thread: one merge at a time. */
typedef struct {
    SDL_Thread  *thread;
    SDL_AtomicInt done;
    int          h;
    uint64_t     connId;
    /* The host's kind and address, to find it again if it joins again
     * during the merge (recAckTarget). */
    bool         playerHost;
    uint32_t     addr;
    char         hostName[JOIN_BOT_HOST_NAME_LEN];
    /* The host's own name, as the .btr markers give it. */
    char         markerHost[JOIN_BOT_HOST_NAME_LEN];
    /* The host's address as text, for the table of asked blocks. */
    char         addrText[BOT_HOST_REC_ASKED_ADDR];
    /* The bot places the server put on this host while the block was open
     * (a copy, for the merge thread): only their files are merged. */
    int          placeCount;
    uint8_t      placeSlot[BOT_HOST_REC_PLACES_MAX];
    uint16_t     placeGen[BOT_HOST_REC_PLACES_MAX];
    char         block[BOT_HOST_REC_BLOCK_LEN];
    char         sessionDir[FILENAME_MAX];
    char         stage[600];
    bool         ok;
    bool         gzipLogs;   /* the thread compresses the plain logs after */
    /* The server that started the merge stopped (serverBotRecShutdown):
     * the answer goes to no host. Read and written on the tick thread. */
    bool         orphan;
    BrainRecMergeStats st;
} RecMergeJob;
static RecMergeJob s_job;

/* ---- Small helpers ------------------------------------------------------- */

static const char *recBase(const char *dir) {
    const char *a = strrchr(dir, '/');
    const char *b = strrchr(dir, '\\');
    if (b != NULL && (a == NULL || b > a)) a = b;
    return a != NULL ? a + 1 : dir;
}

static bool recIsDir(const char *p) {
    SDL_PathInfo pi;
    return SDL_GetPathInfo(p, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY;
}

/* The free space kept, in bytes: REC_DISK_FLOOR_BYTES unless a unit test
 * set what it needs (serverBotRecSetDiskFloor). Set on the tick thread
 * while no merge runs; the merge thread reads it. */
static uint64_t s_recDiskFloor = REC_DISK_FLOOR_BYTES;

/* True when the disk that holds path has less than the floor (s_recDiskFloor)
 * free. An unknown answer counts as enough, as for the server's own
 * recording. */
static bool recDiskLow(const char *path) {
#ifdef _WIN32
    ULARGE_INTEGER freeAvail;
    if (GetDiskFreeSpaceExA(path, &freeAvail, NULL, NULL)) {
        return (uint64_t)freeAvail.QuadPart < s_recDiskFloor;
    }
#else
    struct statvfs vfs;
    if (statvfs(path, &vfs) == 0) {
        return (uint64_t)vfs.f_bavail * (uint64_t)vfs.f_frsize <
               s_recDiskFloor;
    }
#endif
    return false;
}

uint64_t serverBotRecSetDiskFloor(uint64_t bytes) {
    uint64_t was = s_recDiskFloor;
    s_recDiskFloor = bytes;
    return was;
}

static void recHostSafe(const BotHostConn *hc, char *out, size_t sz) {
    char name[JOIN_BOT_HOST_NAME_LEN];
    if (hc->name[0] == '\0' && hc->playerHost) {
        /* A player with no name: the folder takes the player's number. */
        snprintf(name, sizeof(name), "player%u", (unsigned)hc->ownerSlot);
        brainRecSafeName(name, out, sz, false);
        return;
    }
    brainRecSafeName(hc->name, out, sz, false);
}

/* The host's address as text, without its port: part of the key of the
 * table of asked blocks. */
static void recHostAddrText(const BotHostConn *hc, char *out, size_t sz) {
    if (!boloAddrFormatHost(&hc->addr, out, sz) && sz > 0) out[0] = '\0';
}

void serverBotRecNoteAsked(const char *block, int h) {
    char addr[BOT_HOST_REC_ASKED_ADDR];
    const BotHostConn *hc;
    int s;
    if (h < 0 || h >= MAX_BOT_HOSTS) return;
    hc = &udpServer.botHosts[h];
    recHostAddrText(hc, addr, sizeof(addr));
    botHostRecAskedNote(&s_asked, block, hc->name, addr, hc->playerHost);
    /* The bots already on the host when the block opens are recorded into
     * it too. */
    for (s = 0; s < MAX_TANKS; s++) {
        const BotHostSeat *seat = &udpServer.botSeats[s];
        if (seat->state == BOT_SEAT_LOCAL || seat->host != h) continue;
        (void)botHostRecAskedPlace(&s_asked, block, hc->name, addr,
                                   hc->playerHost, (uint8_t)s,
                                   seat->placeGen);
    }
}

void serverBotRecNotePlaced(int h, uint8_t slot, uint16_t gen) {
    char addr[BOT_HOST_REC_ASKED_ADDR];
    const BotHostConn *hc;
    if (h < 0 || h >= MAX_BOT_HOSTS || !s_open || s_block[0] == '\0') return;
    hc = &udpServer.botHosts[h];
    recHostAddrText(hc, addr, sizeof(addr));
    /* The host may be placed before its OPEN is sent. */
    botHostRecAskedNote(&s_asked, s_block, hc->name, addr, hc->playerHost);
    if (!botHostRecAskedPlace(&s_asked, s_block, hc->name, addr,
                              hc->playerHost, slot, gen)) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] the recording of bot %u on Bot Host "
                        "\"%s\" in %s will not be merged: the host has had "
                        "%d bot places in this block", (unsigned)slot,
                        hc->name, s_block, BOT_HOST_REC_PLACES_MAX);
    }
}

static void recSend(int h, uint8_t op, uint8_t flags, uint8_t state,
                    uint32_t a, const char *block) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_REC;
    evt.u.botHostRec.op = op;
    evt.u.botHostRec.flags = flags;
    evt.u.botHostRec.state = state;
    evt.u.botHostRec.a = a;
    if (block != NULL) {
        SDL_strlcpy(evt.u.botHostRec.block, block,
                    sizeof(evt.u.botHostRec.block));
    }
    (void)serverBotHostSendEvent(h, &evt);
}

/* ACK a block. reason: BOT_HOST_REC_FAIL_*; skipped, unused: the host
 * files that could not be read, and that filled no entry. */
static void recSendAck(int h, uint8_t reason, uint32_t skipped,
                       uint32_t unused, const char *block) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_REC;
    evt.u.botHostRec.op = BOT_HOST_REC_OP_ACK;
    evt.u.botHostRec.state = brainRecMergeAckState(reason);
    evt.u.botHostRec.percent = reason;
    evt.u.botHostRec.botsDone = (uint8_t)(skipped > 255u ? 255u : skipped);
    evt.u.botHostRec.botsTotal = (uint8_t)(unused > 255u ? 255u : unused);
    if (block != NULL) {
        SDL_strlcpy(evt.u.botHostRec.block, block,
                    sizeof(evt.u.botHostRec.block));
    }
    (void)serverBotHostSendEvent(h, &evt);
}

static void recCloseFile(BotHostConn *hc) {
    if (hc->recFile != NULL) {
        fclose(hc->recFile);
        hc->recFile = NULL;
    }
    hc->recFileName[0] = '\0';
    hc->recFileOffset = 0;
}

/* Forget the block being received. */
static void recResetUpload(BotHostConn *hc) {
    recCloseFile(hc);
    hc->recBlock[0] = '\0';
    hc->recStage[0] = '\0';
    hc->recNoSession = false;
    hc->recBad = false;
    hc->recAlready = false;
    hc->recAckedEarly = false;
    hc->recFiles = 0;
    hc->recFilesOpened = 0;
    hc->recBytes = 0;
    hc->recDoneOwed = false;
    hc->recDoneFiles = 0;
    hc->recDoneBytes = 0;
    hc->recMergeWant = false;
    /* recConnBytes and recConnFiles stay: see recMergeStart. */
}

/* Delete the staging folder of the block being received and what is in
 * it, unless the merge thread works on that folder now. */
static void recDropStage(BotHostConn *hc) {
    recCloseFile(hc);
    if (hc->recStage[0] == '\0') return;
    if (s_job.thread != NULL && strcmp(s_job.stage, hc->recStage) == 0) return;
    (void)brainRecRemoveTree(REC_ROOT, hc->recStage, NULL, NULL);
}

/* The upload being received is refused for its size, its file count or the
 * free disk: nothing of it is kept, and the host is told now, so it stops
 * sending the rest. The block stays the one being received, refused, so
 * the pieces already sent are dropped as they come. */
static void recRefuseNow(BotHostConn *hc) {
    hc->recBad = true;
    recDropStage(hc);
    if (!hc->recAckedEarly) {
        hc->recAckedEarly = true;
        hc->recRefusedTick = udpServer.tickCount;
        recSendAck((int)(hc - udpServer.botHosts), BOT_HOST_REC_FAIL_BROKEN,
                   0, 0, hc->recBlock);
    }
}

/* An upload refused at its start (a block it was not asked for, or all
 * its merges used) is answered at once with reason, not at its DONE, so
 * the host stops sending it. Once: recAckedEarly, as recRefuseNow. */
static void recRefuseAtStart(BotHostConn *hc, uint8_t reason) {
    if (hc->recAckedEarly) return;
    hc->recAckedEarly = true;
    hc->recRefusedTick = udpServer.tickCount;
    recSendAck((int)(hc - udpServer.botHosts), reason, 0, 0, hc->recBlock);
}

/* ---- Lifecycle ------------------------------------------------------------ */

void transportUdpServerRecOpen(const char *dir, uint32_t tick) {
    if (dir == NULL) return;
    SDL_strlcpy(s_dir, dir, sizeof(s_dir));
    SDL_strlcpy(s_block, recBase(dir), sizeof(s_block));
    if (!brainRecNameOk(s_block, false)) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] the session folder name \"%s\" cannot be "
                        "sent to Bot Hosts; their bots are not recorded",
                        s_block);
        s_open = false;
        s_block[0] = '\0';
        s_seq++;
        return;
    }
    s_open = true;
    s_startTick = tick;
    s_seq++;
}

void transportUdpServerRecClose(void) {
    int h;
    if (!s_open) return;
    s_open = false;
    s_seq++;
    /* The block is finished. The UPLOAD goes out only between games
     * (serverBotRecService): a block closed by the 15-minute roll waits
     * for the game's end, and a block closed at game over goes at once. */
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;
        hc->recUploadOwed = true;
    }
}

/* True when this server recorded, or has session folders from before:
 * only then is a host asked for its recordings. */
static bool recHasSessions(void) {
    return s_seq != 0 || recIsDir(REC_ROOT);
}

void serverBotRecOnLobby(void) {
    int h;
    if (!recHasSessions()) return;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;
        hc->recUploadOwed = true;
    }
}

void serverBotRecOnGameStart(void) {
    int h;
    if (!recHasSessions()) return;   /* no host was asked for an upload */
    /* A game starts: an upload still under way stops where it is, and goes
     * on from there at the next UPLOAD (game over or the lobby). A host
     * from before HOLD meant "stop" ignores it, or only slows down, and
     * sends on during the game; that is accepted. Its merge still waits
     * for the game's end (serverBotRecService). */
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (!udpServer.botHosts[h].connected) continue;
        recSend(h, BOT_HOST_REC_OP_HOLD, 0, 0, 0, NULL);
    }
}

void serverBotRecHostConnected(int h, bool inLobby) {
    BotHostConn *hc = &udpServer.botHosts[h];
    recResetUpload(hc);
    hc->recConnBytes = 0;
    hc->recConnFiles = 0;
    hc->recDiskCheckAt = 0;
    hc->recCapLogged = false;
    bulkReceiverInit(&hc->recRecv);
    hc->recSentSeq = 0;
    hc->recClearSent = 0;
    /* A host may hold blocks from before (the server or the host was
     * stopped): it is asked for them when this server has sessions, at
     * once between games, else at the game's end. */
    hc->recUploadOwed = recHasSessions();
    (void)inLobby;
}

void serverBotRecHostGone(int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    /* An upload that did not reach the merge is deleted: the host sends the
     * block from its first byte when it comes back, so nothing of it is
     * used again, and the files of hosts that left would stay on the disk. */
    recDropStage(hc);
    hc->recStage[0] = '\0';
    hc->recMergeWant = false;
    /* A piece cut off mid-way holds its buffer. */
    if (hc->recRecv.state == BULK_RECV_BODY && hc->recRecv.dst != NULL) {
        free(hc->recRecv.dst);
    }
    bulkReceiverInit(&hc->recRecv);
}

bool serverBotRecBusy(int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    if (hc->recBlock[0] != '\0' || hc->recMergeWant) return true;
    if (hc->recState == BOT_HOST_REC_STATE_UPLOADING) return true;
    return s_job.thread != NULL && s_job.h == h;
}

void serverBotRecRow(int h, uint8_t *state, uint8_t *percent,
                     uint8_t *botsDone, uint8_t *bots) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    bool up = hc->recState == BOT_HOST_REC_STATE_UPLOADING;
    *state = hc->recState;
    *percent = up ? hc->recPercent : 0;
    *bots = up ? hc->recBots : 0;
    *botsDone = up ? hc->recBotsDone : 0;
    if (hc->recMergeWant || (s_job.thread != NULL && s_job.h == h)) {
        *state = BOT_HOST_REC_STATE_MERGING;
        *percent = 0;
        *bots = 0;
        *botsDone = 0;
    }
    if (*state > BOT_HOST_REC_STATE_MERGING) *state = BOT_HOST_REC_STATE_NONE;
    if (*percent > 100) *percent = 100;
    if (*bots > MAX_TANKS) *bots = MAX_TANKS;
    if (*botsDone > *bots) *botsDone = *bots;
}

/* ---- Control from the host ------------------------------------------------ */

void serverBotRecOnControl(int h, const ControlEvent *evt) {
    BotHostConn *hc = &udpServer.botHosts[h];
    const char *block = evt->u.botHostRec.block;

    switch (evt->u.botHostRec.op) {
        case BOT_HOST_REC_OP_STATE: {
            uint8_t st = evt->u.botHostRec.state;
            if (st > BOT_HOST_REC_STATE_MERGING) return;
            if (st == BOT_HOST_REC_STATE_LOWDISK && !hc->recLowDiskLogged) {
                hc->recLowDiskLogged = true;
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[bothost] Bot Host \"%s\" not recording: low "
                                "disk; its bots have no host data in %s",
                                hc->name, s_open ? s_block : "the next block");
                WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] Bot Host \"%s\" not "
                            "recording: low disk", hc->name);
            } else if (st == BOT_HOST_REC_STATE_RECORDING) {
                hc->recLowDiskLogged = false;
            }
            if (st == BOT_HOST_REC_STATE_UPLOADING &&
                hc->recState != BOT_HOST_REC_STATE_UPLOADING) {
                WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                "[bothost] Bot Host \"%s\" sends its "
                                "recordings (%u bots)", hc->name,
                                (unsigned)evt->u.botHostRec.botsTotal);
            }
            /* The lobby row text, each 25%, so the log shows the upload
             * move on. */
            if (st == BOT_HOST_REC_STATE_UPLOADING &&
                (hc->recState != BOT_HOST_REC_STATE_UPLOADING ||
                 evt->u.botHostRec.percent / 25 != hc->recPercent / 25)) {
                WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                "[bothost] %s: uploading recordings %u%%, %u "
                                "of %u bots", hc->name,
                                (unsigned)evt->u.botHostRec.percent,
                                (unsigned)evt->u.botHostRec.botsDone,
                                (unsigned)evt->u.botHostRec.botsTotal);
            }
            hc->recState = st;
            hc->recPercent = evt->u.botHostRec.percent;
            hc->recBots = evt->u.botHostRec.botsTotal;
            hc->recBotsDone = evt->u.botHostRec.botsDone;
            if (st == BOT_HOST_REC_STATE_UPLOADING &&
                evt->u.botHostRec.a <= evt->u.botHostRec.b) {
                hc->recSentKiB = evt->u.botHostRec.a;
                hc->recTotalKiB = evt->u.botHostRec.b;
            } else {
                hc->recSentKiB = 0;
                hc->recTotalKiB = 0;
            }
            return;
        }
        case BOT_HOST_REC_OP_DONE:
            if (!brainRecNameOk(block, false)) return;
            if (strcmp(block, hc->recBlock) != 0) {
                /* Nothing of it came (a block of empty files, or every piece
                 * was lost): an empty upload is still a whole one when it
                 * has no bytes. What came of another block is deleted, not
                 * left on the disk with no upload to use it. */
                recDropStage(hc);
                recResetUpload(hc);
                if (evt->u.botHostRec.b != 0 || evt->u.botHostRec.bHi != 0) {
                    recSendAck(h, BOT_HOST_REC_FAIL_BROKEN, 0, 0, block);
                    return;
                }
                /* No bytes: nothing to merge, nothing to send again. */
                recSendAck(h, BOT_HOST_REC_FAIL_NONE, 0, 0, block);
                return;
            }
            hc->recDoneOwed = true;
            hc->recDoneFiles = evt->u.botHostRec.a;
            hc->recDoneBytes = ((uint64_t)evt->u.botHostRec.bHi << 32) |
                               evt->u.botHostRec.b;
            hc->recDoneTick = udpServer.tickCount;
            if (evt->u.botHostRec.flags & BOT_HOST_REC_F_LOWDISK) {
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[bothost] Bot Host \"%s\" stopped recording "
                                "%s early: low disk", hc->name, block);
            }
            return;
        case BOT_HOST_REC_OP_CLEARED: {
            uint64_t bytes = ((uint64_t)evt->u.botHostRec.b << 32) |
                             evt->u.botHostRec.a;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" deleted its recordings "
                            "of this server: %.1f MB", hc->name,
                            (double)bytes / (1024.0 * 1024.0));
            WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] Bot Host \"%s\" cleared "
                        "%llu bytes", hc->name, (unsigned long long)bytes);
            return;
        }
        default:
            return;
    }
}

/* ---- Pieces --------------------------------------------------------------- */

/* "<block>/<file>/<offset>". */
static bool recParsePath(const char *p, char *block, size_t blockSz,
                         char *file, size_t fileSz, uint32_t *offset) {
    const char *a = strchr(p, '/');
    const char *b;
    size_t n;
    char *end = NULL;
    unsigned long v;
    if (a == NULL) return false;
    b = strchr(a + 1, '/');
    if (b == NULL) return false;
    n = (size_t)(a - p);
    if (n == 0 || n >= blockSz) return false;
    memcpy(block, p, n);
    block[n] = '\0';
    n = (size_t)(b - a - 1);
    if (n == 0 || n >= fileSz) return false;
    memcpy(file, a + 1, n);
    file[n] = '\0';
    if (b[1] < '0' || b[1] > '9') return false;
    v = strtoul(b + 1, &end, 10);
    if (end == NULL || *end != '\0') return false;
    *offset = (uint32_t)v;
    return brainRecNameOk(block, false) && brainRecNameOk(file, true);
}

/* The first piece of a block: make its staging folder in the session
 * folder. A block with no finished session folder here writes nothing. */
static void recStartBlock(BotHostConn *hc, const char *block) {
    char safe[JOIN_BOT_HOST_NAME_LEN];
    char session[FILENAME_MAX];
    char addr[BOT_HOST_REC_ASKED_ADDR];
    int n;
    /* What the last upload left in its staging folder is not used again. */
    recDropStage(hc);
    recResetUpload(hc);
    SDL_strlcpy(hc->recBlock, block, sizeof(hc->recBlock));
    hc->recLastTick = udpServer.tickCount;
    recHostSafe(hc, safe, sizeof(safe));
    n = snprintf(session, sizeof(session), REC_ROOT "/%s", block);
    if (n < 0 || (size_t)n >= sizeof(session) || !recIsDir(session) ||
        (s_open && strcmp(block, s_block) == 0)) {
        hc->recNoSession = true;
        return;
    }
    recHostAddrText(hc, addr, sizeof(addr));
    switch (botHostRecAskedUpload(&s_asked, block, hc->name, addr,
                                  hc->playerHost)) {
        case BOT_HOST_REC_UPLOAD_OK:
            break;
        case BOT_HOST_REC_UPLOAD_NOT_ASKED:
            /* This server never opened that block to a host of this name
             * at this address. */
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" sent recordings for "
                            "%s, a block it was not asked to record; "
                            "refused", hc->name, block);
            hc->recNoSession = true;
            recRefuseAtStart(hc, BOT_HOST_REC_FAIL_NO_SESSION);
            return;
        case BOT_HOST_REC_UPLOAD_TOO_MANY:
        default:
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" sent recordings for "
                            "%s after %d merges of that block from its "
                            "address; no more are taken",
                            hc->name, block, BOT_HOST_REC_MERGES_MAX);
            hc->recNoSession = true;
            hc->recAlready = true;
            recRefuseAtStart(hc, BOT_HOST_REC_FAIL_NO_FILL);
            return;
    }
    /* The connection number keeps two hosts with one name (each named
     * "Bot Host" when no --name is given) out of one staging folder. */
    n = snprintf(hc->recStage, sizeof(hc->recStage), "%s/bothost_%s_%d.upload",
                 session, safe, (int)(hc - udpServer.botHosts));
    if (n < 0 || (size_t)n >= sizeof(hc->recStage)) {
        hc->recStage[0] = '\0';
        hc->recBad = true;
        return;
    }
    if (s_job.thread != NULL && strcmp(s_job.stage, hc->recStage) == 0) {
        /* The merge thread reads this folder now. */
        hc->recBad = true;
        return;
    }
    /* Files an earlier upload left here (a host that stopped part way, or a
     * refused upload) are deleted, so the folder never holds more than one
     * upload and the merge takes only what this upload sent. */
    (void)brainRecRemoveTree(REC_ROOT, hc->recStage, NULL, NULL);
    if (!SDL_CreateDirectory(hc->recStage)) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] cannot make %s (%s); the recordings of Bot "
                        "Host \"%s\" are refused", hc->recStage,
                        SDL_GetError(), hc->name);
        hc->recBad = true;
        return;
    }
    /* A new block checks the disk at once. */
    hc->recDiskCheckAt = hc->recConnBytes;
}

static void recPiece(BotHostConn *hc, const BulkStreamHeader *hd,
                     const uint8_t *data) {
    char block[BOT_HOST_REC_BLOCK_LEN];
    char file[96];
    uint32_t offset = 0;
    uint32_t size = hd->gen;   /* the whole file's size */

    if (!recParsePath(hd->path, block, sizeof(block), file, sizeof(file),
                      &offset)) {
        hc->recBad = true;
        return;
    }
    if (strcmp(block, hc->recBlock) != 0) {
        recStartBlock(hc, block);
    } else if (hc->recAckedEarly && offset == 0 &&
               udpServer.tickCount - hc->recRefusedTick >
                   REC_REFUSED_IGNORE_TICKS) {
        /* The host was told this upload is refused and now sends the block
         * again from its first byte. */
        recStartBlock(hc, block);
    }
    hc->recLastTick = udpServer.tickCount;
    if (hc->recBad || hc->recNoSession) return;
    if (hc->recBytes + hd->totalSize > REC_UPLOAD_MAX_BYTES) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] the recordings of Bot Host \"%s\" for %s "
                        "are larger than %llu bytes; refused", hc->name,
                        hc->recBlock, (unsigned long long)REC_UPLOAD_MAX_BYTES);
        recRefuseNow(hc);
        return;
    }
    if (hc->recConnBytes + hd->totalSize > REC_CONN_MAX_BYTES) {
        /* Once for the connection: a host that names a new block with each
         * piece would write this line for each. */
        if (!hc->recCapLogged) {
            hc->recCapLogged = true;
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" sent more than %llu "
                            "bytes of recordings with no upload merged; %s "
                            "and its later uploads are refused",
                            hc->name, (unsigned long long)REC_CONN_MAX_BYTES,
                            hc->recBlock);
        }
        recRefuseNow(hc);
        return;
    }
    if (hc->recConnBytes >= hc->recDiskCheckAt) {
        hc->recDiskCheckAt = hc->recConnBytes + REC_DISK_CHECK_BYTES;
        if (recDiskLow(hc->recStage)) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] the disk has less than %.0f GB free; "
                            "the recordings of Bot Host \"%s\" for %s are "
                            "refused",
                            (double)s_recDiskFloor / (1024.0 * 1024.0 * 1024.0),
                            hc->name, hc->recBlock);
            recRefuseNow(hc);
            return;
        }
    }
    if (offset == 0 || strcmp(file, hc->recFileName) != 0) {
        char path[800];
        int n;
        recCloseFile(hc);
        if (offset != 0) {   /* a file must start at its first byte */
            hc->recBad = true;
            return;
        }
        /* Count each file when it opens: a file that never completes
         * still made a file in the staging folder. */
        if (hc->recFilesOpened >= REC_UPLOAD_MAX_FILES ||
            hc->recConnFiles >= REC_CONN_MAX_FILES) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] the recordings of Bot Host \"%s\" for "
                            "%s have too many files (%u in the upload, %u "
                            "since the last merge); refused", hc->name,
                            hc->recBlock, (unsigned)hc->recFilesOpened,
                            (unsigned)hc->recConnFiles);
            recRefuseNow(hc);
            return;
        }
        n = snprintf(path, sizeof(path), "%s/%s", hc->recStage, file);
        if (n < 0 || (size_t)n >= sizeof(path)) {
            hc->recBad = true;
            return;
        }
        hc->recFile = fopen(path, "wb");
        if (hc->recFile == NULL) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET, "[bothost] cannot write %s", path);
            hc->recBad = true;
            return;
        }
        hc->recFilesOpened++;
        hc->recConnFiles++;
        SDL_strlcpy(hc->recFileName, file, sizeof(hc->recFileName));
        hc->recFileOffset = 0;
    }
    if (offset != hc->recFileOffset ||
        (uint64_t)offset + hd->totalSize > size) {
        hc->recBad = true;
        recCloseFile(hc);
        return;
    }
    if (hd->totalSize > 0 &&
        fwrite(data, 1, hd->totalSize, hc->recFile) != hd->totalSize) {
        hc->recBad = true;
        recCloseFile(hc);
        return;
    }
    hc->recFileOffset += hd->totalSize;
    hc->recBytes += hd->totalSize;
    hc->recConnBytes += hd->totalSize;
    if (hc->recFileOffset == size) {
        recCloseFile(hc);
        hc->recFiles++;
    }
}

void serverBotRecPiece(int h, const BulkStreamHeader *hd,
                       const uint8_t *data) {
    if (h < 0 || h >= MAX_BOT_HOSTS || hd == NULL) return;
    recPiece(&udpServer.botHosts[h], hd, data);
}

typedef struct {
    int h;
} RecSinkCtx;

static uint8_t *recBulkBegin(void *ctx, const BulkStreamHeader *hd) {
    (void)ctx;
    if (hd->kind != BULK_KIND_REC_CHUNK) return NULL;
    if (hd->totalSize > REC_PIECE_MAX) return NULL;
    return (uint8_t *)malloc(hd->totalSize > 0 ? hd->totalSize : 1);
}

static void recBulkComplete(void *ctx, const BulkStreamHeader *hd,
                            uint8_t *buf) {
    RecSinkCtx *c = (RecSinkCtx *)ctx;
    serverBotRecPiece(c->h, hd, buf);
    free(buf);
}

void serverBotRecDrainBulk(int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    BulkRecvSink sink;
    RecSinkCtx ctx;
    uint8_t frag[CHANNEL_MAX_SEG];
    uint16_t fragLen = sizeof(frag);
    ctx.h = h;
    sink.onBegin = recBulkBegin;
    sink.onComplete = recBulkComplete;
    sink.ctx = &ctx;
    while (channelReceive(&hc->channelMux, CHANNEL_BULK, frag, &fragLen)) {
        bulkReceiverFeed(&hc->recRecv, frag, fragLen, &sink);
        fragLen = sizeof(frag);
    }
}

/* ---- Merge ---------------------------------------------------------------- */

/* A merge line goes to the console, to the WINBOLO_LOG file, and to
 * bothost_merge.log in the session folder (the folder BrainTest loads),
 * so a block with empty host entries says why. */
static void recMergeNote(const char *sessionDir, const char *line) {
    char path[1100];
    FILE *f;
    WB_CONSOLE_INFO(WB_LOG_CAT_NET, "%s", line);
    if (sessionDir == NULL || sessionDir[0] == '\0') return;
    snprintf(path, sizeof(path), "%s/bothost_merge.log", sessionDir);
    f = fopen(path, "ab");
    if (f == NULL) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

static void recMergeLog(void *ctx, const char *line) {
    recMergeNote((const char *)ctx, line);
}

/* Before the merge: a host file for a bot place the server did not put on
 * this host while the block was open is taken out of the merge. It is
 * renamed, so the merge keeps it as a raw copy in bothost_raw/ and fills
 * nothing from it. The marker's host name alone does not stop this: two
 * hosts can give one name, and a host can take the name of one that left. */
static void recMergeDropUnplaced(RecMergeJob *j) {
    char **names;
    int n = 0, e, dropped = 0;
    names = SDL_GlobDirectory(j->stage, "*" HOSTREC_EXT, 0, &n);
    if (names == NULL) return;
    for (e = 0; e < n; e++) {
        char path[FILENAME_MAX + 128], to[FILENAME_MAX + 160];
        HostRecReader r;
        bool placed = false;
        int i;
        if (strchr(names[e], '/') != NULL || strchr(names[e], '\\') != NULL) {
            continue;
        }
        SDL_snprintf(path, sizeof(path), "%s/%s", j->stage, names[e]);
        if (!hostRecReaderOpen(&r, path)) continue;   /* the merge skips it */
        for (i = 0; i < j->placeCount; i++) {
            if (j->placeSlot[i] == r.hdr.slot &&
                j->placeGen[i] == r.hdr.placeGen) {
                placed = true;
                break;
            }
        }
        hostRecReaderClose(&r);
        if (placed) continue;
        SDL_snprintf(to, sizeof(to), "%s.notplaced", path);
        if (SDL_RenamePath(path, to)) dropped++;
        else (void)SDL_RemovePath(path);
    }
    SDL_free(names);
    /* The print2 logs the same way: print2_bot<N>.log (or .gz, .zst) is
     * merged by tick into bot N's own log, so a host may send it only for
     * a bot the server put on that host. Any place of that bot counts: a
     * log has no place number. */
    names = SDL_GlobDirectory(j->stage, "print2_bot*", 0, &n);
    for (e = 0; names != NULL && e < n; e++) {
        char path[FILENAME_MAX + 128], to[FILENAME_MAX + 160];
        const char *digits = names[e] + 10;
        char *end = NULL;
        long slot;
        bool placed = false;
        int i;
        if (strchr(names[e], '/') != NULL || strchr(names[e], '\\') != NULL) {
            continue;
        }
        {
            /* Only a file this step renamed before (its name ends in
             * .notplaced) is skipped: a host's file with .notplaced inside
             * its name is still checked. */
            static const char notPlaced[] = ".notplaced";
            size_t nl = strlen(names[e]);
            if (nl >= sizeof(notPlaced) - 1 &&
                strcmp(names[e] + nl - (sizeof(notPlaced) - 1), notPlaced) ==
                    0) {
                continue;
            }
        }
        slot = strtol(digits, &end, 10);
        if (end != digits && slot >= 0 && slot < MAX_TANKS) {
            for (i = 0; i < j->placeCount; i++) {
                if (j->placeSlot[i] == (int)slot) {
                    placed = true;
                    break;
                }
            }
        }
        if (placed) continue;
        SDL_snprintf(path, sizeof(path), "%s/%s", j->stage, names[e]);
        SDL_snprintf(to, sizeof(to), "%s.notplaced", path);
        if (SDL_RenamePath(path, to)) dropped++;
        else (void)SDL_RemovePath(path);
    }
    SDL_free(names);
    if (dropped > 0) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] %d recording file(s) from Bot Host \"%s\" "
                        "for %s are for bots the server did not put on that "
                        "host; they are not merged", dropped, j->hostName,
                        j->block);
    }
}

/* The print2 merge's check (brainRecMergeSetGoOn): go on while the disk
 * that holds the merged log keeps REC_DISK_FLOOR_BYTES free. The pieces of
 * an upload are checked as they come; this checks what the merge itself
 * writes, which can be much more than the upload. */
static bool recMergeGoOn(const char *outPath) {
    /* The folder of the file: Windows' free space call takes a folder. */
    char dir[FILENAME_MAX];
    char *cut, *cut2;
    SDL_strlcpy(dir, outPath, sizeof(dir));
    cut = strrchr(dir, '/');
    cut2 = strrchr(dir, '\\');
    if (cut2 != NULL && (cut == NULL || cut2 > cut)) cut = cut2;
    if (cut != NULL && cut != dir) *cut = '\0';
    return !recDiskLow(dir);
}

static int SDLCALL recMergeThread(void *data) {
    RecMergeJob *j = (RecMergeJob *)data;
    brainRecMergeSetGoOn(recMergeGoOn);
    recMergeDropUnplaced(j);
    j->ok = brainRecMergeDir(j->sessionDir, j->stage, j->hostName,
                             j->markerHost, &j->st, recMergeLog,
                             j->sessionDir);
    /* The compression of the merged logs runs here too, so the tick thread never
     * waits for it. brainRecordCompressLogsNow takes the folder's lock. */
    if (j->gzipLogs) {
        brainRecordCompressLogsNow(j->sessionDir);
    }
    SDL_SetAtomicInt(&j->done, 1);
    return 0;
}

/* The IPv4 address (network order) of a plain or mapped IPv4 host address,
 * or 0. The merge job keys a host by this. */
static uint32_t recHostV4(const BoloAddr *a) {
    struct in_addr v4;
    if (!boloAddrV4(a, &v4)) return 0;
    return (uint32_t)v4.s_addr;
}

/* Start the merge of host h's finished upload. */
static void recMergeStart(int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    char safe[JOIN_BOT_HOST_NAME_LEN];
    memset(&s_job, 0, sizeof(s_job));
    s_job.h = h;
    s_job.connId = hc->connId;
    s_job.playerHost = hc->playerHost;
    s_job.addr = recHostV4(&hc->addr);
    recHostSafe(hc, safe, sizeof(safe));
    SDL_strlcpy(s_job.hostName, safe, sizeof(s_job.hostName));
    SDL_strlcpy(s_job.markerHost, hc->name, sizeof(s_job.markerHost));
    recHostAddrText(hc, s_job.addrText, sizeof(s_job.addrText));
    SDL_strlcpy(s_job.block, hc->recBlock, sizeof(s_job.block));
    /* Each merge keeps the uploaded files in bothost_raw/: counted, so one
     * host cannot fill that folder by sending a block again and again. */
    botHostRecAskedMergeStarted(&s_asked, hc->recBlock, hc->name,
                                s_job.addrText, hc->playerHost);
    s_job.placeCount = botHostRecAskedPlaces(&s_asked, hc->recBlock, hc->name,
                                             s_job.addrText, hc->playerHost,
                                             s_job.placeSlot, s_job.placeGen,
                                             BOT_HOST_REC_PLACES_MAX);
    snprintf(s_job.sessionDir, sizeof(s_job.sessionDir), REC_ROOT "/%s",
             hc->recBlock);
    SDL_strlcpy(s_job.stage, hc->recStage, sizeof(s_job.stage));
    SDL_SetAtomicInt(&s_job.done, 0);
    /* The brains' log writer keeps the session's print2 logs open, and an
     * open file cannot be replaced by its merged copy. Close them; the
     * writer opens them again at its next line. */
    brainCoreReleaseLogFiles();
    /* The merge's output follows the compression rule: a folder the recorder still
     * compresses later is left to it; any other gets its plain logs compressed
     * on the merge thread. Asked here, on the tick thread, as the recorder's
     * own state is the tick thread's. */
    s_job.gzipLogs = !brainRecordLogCompressPending(s_job.sessionDir);
    {
        char line[1400];
        snprintf(line, sizeof(line), "[bothost] merging the recordings of Bot "
                 "Host \"%s\" into %s (%u files, %.1f MB)", hc->name,
                 s_job.sessionDir, (unsigned)hc->recFiles,
                 (double)hc->recBytes / (1024.0 * 1024.0));
        recMergeNote(s_job.sessionDir, line);
    }
    s_job.thread = SDL_CreateThread(recMergeThread, "brainrec_merge", &s_job);
    if (s_job.thread == NULL) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] cannot start the merge thread (%s); the "
                        "files stay in %s", SDL_GetError(), s_job.stage);
        recSendAck(h, BOT_HOST_REC_FAIL_NO_THREAD, 0, 0, hc->recBlock);
        /* recResetUpload forgets the folder, so it is not deleted. */
        recResetUpload(hc);
        return;
    }
    /* The upload state goes; the job holds what the merge needs. Its bytes
     * went to the merge, so the connection's totals start again. */
    recResetUpload(hc);
    hc->recConnBytes = 0;
    hc->recConnFiles = 0;
    hc->recDiskCheckAt = 0;
    hc->recCapLogged = false;
}

/* The host a merge's ACK goes to: the connection that sent the upload,
 * or, when that host went and joined again while the merge ran, its new
 * connection: the same name, kind and address. Without this the ACK was
 * lost, the host never marked the block uploaded and sent it all again.
 * A new connection that is sending this block again now gets no ACK (its
 * own upload gets one). -1: none. hostSafe: recHostSafe's name. */
int serverBotRecAckTarget(int was, uint64_t connId, bool playerHost,
                          uint32_t addr, const char *hostSafe,
                          const char *block) {
    int h;
    if (was >= 0 && was < MAX_BOT_HOSTS &&
        udpServer.botHosts[was].connected &&
        udpServer.botHosts[was].connId == connId) {
        return was;
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        const BotHostConn *hc = &udpServer.botHosts[h];
        char safe[JOIN_BOT_HOST_NAME_LEN];
        if (!hc->connected || hc->playerHost != playerHost) continue;
        if (recHostV4(&hc->addr) != addr) continue;
        recHostSafe(hc, safe, sizeof(safe));
        if (strcmp(safe, hostSafe) != 0) continue;
        if (strcmp(hc->recBlock, block) == 0 || hc->recMergeWant ||
            hc->recState == BOT_HOST_REC_STATE_UPLOADING) {
            return -1;
        }
        return h;
    }
    return -1;
}

static void recMergeFinish(void) {
    int h = s_job.h;
    uint8_t reason;
    uint8_t ack;
    SDL_WaitThread(s_job.thread, NULL);
    s_job.thread = NULL;
    reason = brainRecMergeVerdict(s_job.ok, &s_job.st);
    ack = brainRecMergeAckState(reason);
    {
        char line[1400];
        snprintf(line, sizeof(line), "[bothost] merge of Bot Host \"%s\" into "
                 "%s %s: %u host files used (%u filled no entry), %u "
                 "skipped, %u frames, %u hosted entries (%u filled, %u a few "
                 "thinks old, %u with no host data); answer: %s%s",
                 s_job.hostName, s_job.sessionDir,
                 s_job.ok ? "done" : "done in part",
                 (unsigned)s_job.st.hostFiles,
                 (unsigned)s_job.st.hostFilesUnused,
                 (unsigned)s_job.st.hostFilesSkipped,
                 (unsigned)s_job.st.frames, (unsigned)s_job.st.markers,
                 (unsigned)s_job.st.filled, (unsigned)s_job.st.stale,
                 (unsigned)s_job.st.missing,
                 reason == BOT_HOST_REC_FAIL_NONE
                     ? "merged" : brainRecMergeFailText(reason),
                 reason != BOT_HOST_REC_FAIL_NONE &&
                         ack == BOT_HOST_REC_ACK_MERGED
                     ? " (sent as merged: the files are kept in bothost_raw/, "
                       "and sending them again fills nothing more)"
                     : "");
        recMergeNote(s_job.sessionDir, line);
    }
    /* The server that took the upload is gone: a host of the server that
     * runs now did not send it, whatever its connection id is. */
    if (s_job.orphan) return;
    /* The uploaded files stay in the session's bothost_raw/ either way.
     * MERGED marks the block uploaded on the host; FAILED has it send the
     * block again. The host keeps its copy in both cases. */
    h = serverBotRecAckTarget(s_job.h, s_job.connId, s_job.playerHost,
                              s_job.addr, s_job.hostName, s_job.block);
    if (h >= 0) {
        if (h != s_job.h) {
            char line[600];
            snprintf(line, sizeof(line), "[bothost] Bot Host \"%s\" joined "
                     "again during the merge; the answer goes to its new "
                     "connection", s_job.hostName);
            recMergeNote(s_job.sessionDir, line);
        }
        recSendAck(h, reason, s_job.st.hostFilesSkipped,
                   s_job.st.hostFilesUnused, s_job.block);
    }
}

void serverBotRecShutdown(void) {
    if (s_job.thread != NULL) s_job.orphan = true;
}

/* ---- Per tick --------------------------------------------------------------- */

static uint8_t recOpenFlags(int *poolMode) {
    int p2 = 1, pool = 1, viz = 1, jsonl = 1;
    bool recViz = true;
    uint8_t f = 0;
    luaBrainsGetDebugParts(&p2, &pool, &viz, &jsonl);
    brainRecordGetParts(&recViz, poolMode);
    if (recViz && viz) f |= BOT_HOST_REC_F_VIZ;
    if (p2) f |= BOT_HOST_REC_F_PRINT2;
    if (jsonl) f |= BOT_HOST_REC_F_JSONL;
    if (pool && *poolMode != 0) f |= BOT_HOST_REC_F_POOL;
    /* The hosts record the pool in the server's own format: raw when this
     * server records raw (-bd-pool-format raw, the default), else JSON. The
     * reader takes both. */
    if ((f & BOT_HOST_REC_F_POOL) &&
        brainRecordGetPoolFormat() == BRAINREC_POOL_FORMAT_RAW) {
        f |= BOT_HOST_REC_F_POOL_RAW;
    }
    return f;
}

bool serverBotRecUploadsNow(int state, bool mapRotate) {
    if (mapRotate) return true;
    return state == (int)serverStateLobby || state == (int)serverStateGameOver;
}

void serverBotRecService(ServerSim *sim, bool betweenGames) {
    int h;
    (void)sim;

    if (s_job.thread != NULL && SDL_GetAtomicInt(&s_job.done) != 0) {
        recMergeFinish();
    }

    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;

        if (s_clearGen != 0 && hc->recClearSent != s_clearGen) {
            hc->recClearSent = s_clearGen;
            recSend(h, BOT_HOST_REC_OP_CLEAR, 0, 0, s_clearId, NULL);
        }
        if (s_seq != 0 && hc->recSentSeq != s_seq) {
            hc->recSentSeq = s_seq;
            if (s_open) {
                int poolMode = 0;
                uint8_t f = recOpenFlags(&poolMode);
                recSend(h, BOT_HOST_REC_OP_OPEN, f, (uint8_t)poolMode,
                        s_startTick, s_block);
                serverBotRecNoteAsked(s_block, h);
            } else {
                recSend(h, BOT_HOST_REC_OP_CLOSE, 0, 0, 0, NULL);
            }
        }
        if (hc->recUploadOwed && betweenGames) {
            /* Owed during a game: kept until the game ends. */
            hc->recUploadOwed = false;
            /* Never BOT_HOST_REC_F_PACED now. a: this server's wide bulk
             * ring, which a newer host sends into; an older host leaves a
             * alone and keeps the built-in ring. */
            recSend(h, BOT_HOST_REC_OP_UPLOAD, 0, 0,
                    serverBotHostBulkWide(h), NULL);
        }
        if (hc->recAckedEarly && !hc->recDoneOwed &&
            udpServer.tickCount - hc->recRefusedTick >
                REC_REFUSED_IGNORE_TICKS) {
            /* A refused upload was answered when it was refused, and the
             * host sends no DONE for it: after the time in which its late
             * pieces are dropped, the host no longer counts as sending. */
            recDropStage(hc);
            recResetUpload(hc);
        }
        if (hc->recBlock[0] != '\0' && !hc->recDoneOwed &&
            !hc->recMergeWant && !hc->recAckedEarly) {
            if (!betweenGames) {
                /* The host holds its upload while a game runs. */
                hc->recLastTick = udpServer.tickCount;
            } else if (udpServer.tickCount - hc->recLastTick >
                       REC_IDLE_TICKS) {
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[bothost] the recordings of Bot Host \"%s\" "
                                "for %s stopped part way (no piece and no "
                                "end in %u s); dropped, it sends them again "
                                "later", hc->name, hc->recBlock,
                                (unsigned)(REC_IDLE_TICKS / 50u));
                recDropStage(hc);
                recResetUpload(hc);
            }
        }
        if (hc->recDoneOwed && hc->recNoSession && hc->recAlready) {
            /* All the merges of this block for its address are used:
             * sending it again never helps, so the host is told to mark it
             * uploaded. The files of each merge are in the session's
             * bothost_raw/. Answered already when it was refused at its
             * start. */
            if (!hc->recAckedEarly) {
                recSendAck(h, BOT_HOST_REC_FAIL_NO_FILL, 0, 0, hc->recBlock);
            }
            recResetUpload(hc);
        } else if (hc->recDoneOwed && hc->recNoSession) {
            /* Nothing of it was written. */
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] the recordings of Bot Host \"%s\" for "
                            "%s are refused: the server has no such finished "
                            "session folder", hc->name, hc->recBlock);
            if (!hc->recAckedEarly) {
                recSendAck(h, BOT_HOST_REC_FAIL_NO_SESSION, 0, 0,
                           hc->recBlock);
            }
            recResetUpload(hc);
        } else if (hc->recDoneOwed) {
            bool whole = hc->recBytes == hc->recDoneBytes &&
                         hc->recFiles == hc->recDoneFiles &&
                         hc->recFile == NULL;
            if (hc->recBad || (!whole && udpServer.tickCount - hc->recDoneTick >
                                             REC_DONE_WAIT_TICKS)) {
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[bothost] the recordings of Bot Host \"%s\" "
                                "for %s came in broken (%u of %u files, %llu "
                                "of %llu bytes); it sends them again later",
                                hc->name, hc->recBlock, (unsigned)hc->recFiles,
                                (unsigned)hc->recDoneFiles,
                                (unsigned long long)hc->recBytes,
                                (unsigned long long)hc->recDoneBytes);
                /* An upload refused part way was answered then. */
                if (!hc->recAckedEarly) {
                    recSendAck(h, BOT_HOST_REC_FAIL_BROKEN, 0, 0,
                               hc->recBlock);
                }
                recDropStage(hc);
                recResetUpload(hc);
            } else if (whole) {
                hc->recDoneOwed = false;
                hc->recMergeWant = true;
            }
        }
    }

    /* A merge starts only between games: it reads and writes the whole
     * block, and the brains' log files are closed for it. A merge started
     * in the lobby runs on to its end on its thread if a game starts. */
    if (s_job.thread == NULL && betweenGames) {
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            BotHostConn *hc = &udpServer.botHosts[h];
            if (hc->connected && hc->recMergeWant) {
                recMergeStart(h);
                break;
            }
        }
    }
}

/* ---- Console ------------------------------------------------------------------ */

typedef struct {
    uint64_t bytes;
    uint32_t files;
    bool     ok;
} ClearCtx;

static SDL_EnumerationResult SDLCALL recClearEntry(void *userdata,
                                                   const char *dirname,
                                                   const char *fname) {
    ClearCtx *c = (ClearCtx *)userdata;
    char path[FILENAME_MAX];
    uint64_t b = 0;
    uint32_t f = 0;
    (void)dirname;
    if (strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) {
        return SDL_ENUM_CONTINUE;
    }
    if (s_open && strcmp(fname, s_block) == 0) return SDL_ENUM_CONTINUE;
    snprintf(path, sizeof(path), REC_ROOT "/%s", fname);
    if (!brainRecRemoveTree(REC_ROOT, path, &b, &f)) c->ok = false;
    c->bytes += b;
    c->files += f;
    return SDL_ENUM_CONTINUE;
}

/* A random id for a cleardebug run, never 0 and never the last one. */
static uint32_t recNewClearId(void) {
    uint32_t id = 0;
    uint8_t b[4];
    if (machineRandomBytes(b, sizeof(b))) {
        id = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
             ((uint32_t)b[3] << 24);
    }
    /* No system random source: the clock, which differs between runs and
     * between restarts. */
    if (id == 0) id = (uint32_t)SDL_GetTicksNS() ^ (uint32_t)time(NULL);
    if (id == 0 || id == s_clearId) id = s_clearId + 1u;
    if (id == 0) id = 1;
    return id;
}

bool transportUdpServerClearDebug(char *msg, size_t msgLen) {
    ClearCtx c;
    int h, hosts = 0;
    if (s_job.thread != NULL) {
        snprintf(msg, msgLen, "cleardebug refused: a Bot Host merge runs now");
        return false;
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        const BotHostConn *hc = &udpServer.botHosts[h];
        if (hc->connected && (hc->recBlock[0] != '\0' || hc->recMergeWant)) {
            snprintf(msg, msgLen, "cleardebug refused: Bot Host \"%s\" sends "
                     "its recordings now", hc->name);
            return false;
        }
    }
    memset(&c, 0, sizeof(c));
    c.ok = true;
    if (recIsDir(REC_ROOT)) {
        (void)SDL_EnumerateDirectory(REC_ROOT, recClearEntry, &c);
    }
    s_clearGen++;
    s_clearId = recNewClearId();
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected) hosts++;
    }
    snprintf(msg, msgLen, "cleardebug: deleted %.1f MB in %u files from "
             REC_ROOT "/%s%s%s; %d connected Bot Hosts delete theirs now, "
             "others when they next connect",
             (double)c.bytes / (1024.0 * 1024.0), (unsigned)c.files,
             s_open ? " (kept the open block " : "", s_open ? s_block : "",
             s_open ? ")" : "", hosts);
    if (!c.ok) {
        SDL_strlcat(msg, "; some files could not be deleted", msgLen);
    }
    WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] %s", msg);
    return c.ok;
}

bool transportUdpServerBrainMerge(const char *sessionDir, const char *hostDir,
                                  char *msg, size_t msgLen) {
    BrainRecMergeStats st;
    bool ok;
    bool busy;
    bool pending;
    if (sessionDir == NULL || hostDir == NULL || sessionDir[0] == '\0' ||
        hostDir[0] == '\0') {
        snprintf(msg, msgLen, "Usage: brainmerge <session dir> <host dir>");
        return false;
    }
    if (!recIsDir(sessionDir) || !recIsDir(hostDir)) {
        snprintf(msg, msgLen, "brainmerge: %s or %s is not a folder",
                 sessionDir, hostDir);
        return false;
    }
    /* This runs on the console's thread. s_open, s_block and the
     * recorder's state belong to the tick thread, so read them under the
     * server mutex. The merge and the compression only work on files (the folder
     * lock keeps them apart from the recorder's own compression), so they run
     * without the mutex and the game goes on. */
    threadsWaitForMutex();
    busy = s_open && strcmp(recBase(sessionDir), s_block) == 0;
    threadsReleaseMutex();
    if (busy) {
        snprintf(msg, msgLen, "brainmerge refused: %s is recording now",
                 sessionDir);
        return false;
    }
    /* The console names a folder, not a host: any host's markers fill. */
    ok = brainRecMergeDir(sessionDir, hostDir, recBase(hostDir), NULL, &st,
                          recMergeLog, NULL);
    /* The compression rule, as for an upload. The console's thread waits for the
     * merge anyway, so the compression runs here too, in line, and the recorder's
     * table of compression threads is not changed from this thread. */
    threadsWaitForMutex();
    pending = brainRecordLogCompressPending(sessionDir);
    if (!pending) brainCoreReleaseLogFiles();
    threadsReleaseMutex();
    if (!pending) brainRecordCompressLogsNow(sessionDir);
    snprintf(msg, msgLen, "brainmerge %s: %u frames, %u hosted entries (%u "
             "filled, %u a few thinks old, %u with no host data)%s",
             sessionDir, (unsigned)st.frames, (unsigned)st.markers,
             (unsigned)st.filled, (unsigned)st.stale, (unsigned)st.missing,
             ok ? "" : "; some files were kept beside it");
    return ok;
}
