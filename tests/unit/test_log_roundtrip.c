/*
 * Round-trip coverage for the dedicated-server replay log writer.
 *
 * Drives log.c's public API the same way the dedicated server does
 * (logStart → logAddEvent → logWriteTick → logStop), reads the
 * resulting .wbv back out of the zip, and walks the inner log.dat byte
 * stream by hand to assert every event we wrote comes back in order
 * with a clean LOG_QUIT terminator.
 *
 * The stream is format v2: plaintext (no XOR obfuscation), with each
 * event record framed as [type][u16 big-endian payload length][payload].
 *
 * Specifically asserts the snapshot continuity invariant:
 *   - When logWriteSnapshot fires WITH events queued, the events queued
 *     before it and the events written after it must both still decode in
 *     order — the snapshot marker and body must not knock the stream out
 *     of alignment. (Guards the regression behind the fix in commit
 *     18ad9be.)
 *
 * The walker here is intentionally independent of src/logviewer/'s
 * reader — it's the wire-format spec encoded as C. A writer-side bug
 * that produces bytes the production reader doesn't expect will fail
 * here too, but the failure mode is local to the walker so the
 * diagnostic is the actual byte position and decoded code, not a
 * generic "log is corrupt" dialog.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "bolo_rand.h"      /* bolo_srand: both rounds draw the same numbers */
#include "input_packet.h"   /* PING_KIND_* — log_Ping's kind byte */
#include "log.h"
#include "server_sim.h"
#include "server_sim_internal.h"  /* serverSimLagLogDue, playerPing, statLastRewindTicks */
#include "server_lifecycle.h"      /* serverOverrunStatsDue */
#include "overrun_record.h"         /* log_OverrunStats payload */
#include "slow_tick_record.h"       /* log_SlowTick payload */
#include "bothost_record.h"         /* log_BotHostData payload */
#include "bot_host_link.h"           /* BotHostNoMove */
#include "transport_udp.h"          /* transportUdpServerSetBotHostRecord */
#include "transport_udp_server_internal.h" /* serverBotHostRecordPut */
#include "builder_check_record.h"   /* log_BuilderCheck payload */
#include "pause_record.h"           /* log_Pause and log_Resume payloads */
#include "players.h"                /* playersSetClientFlags, PLAYER_FLAG_* */
#include "spectator_ring.h"         /* what spectators are sent */
#include "log_internal.h"           /* logSetSpectatorRing */
#include "pause_state.h"            /* SIM_PAUSE_REASON_*, SIM_PAUSE_WHO_* */
#include "everard_map.h"            /* E_MAP — a game with no player in it */
#include <SDL3/SDL.h>               /* SDL_Delay, SDL_CreateThread — wall time and a second thread */
#include "threads.h"                /* threadsWaitForMutex — the caller of a pause record holds it */
#include "server_sim_lifecycle.h"   /* serverSimLocalTick — a frame, paused or not */
#include "server_sim_join.h"        /* serverSimSetRejoinAddress — a player's address */
#include "bolo_addr.h"              /* boloAddrParse */
#include "game_sim.h"       /* GameSim.tanks — set the stocks a snapshot records */
#include "tank.h"           /* tankSetShells / tankSetMines / ... */
#include "unzip.h"
#include "replay_harness.h"   /* replayHarnessDecodeFile: the viewer's read of a file */
#include "test_harness.h"

/* -------- Wire-format walker (self-contained on purpose) ---------- */

/* Per-event "bytes-after-code-byte" table. For variable-length
 * events (pstr suffix) the entry is -1 and the walker handles them
 * inline. Indexed by logitem code. The three spectator events (50..52)
 * are missing and decode as unknown; nothing emits them yet. */
static int eventFixedBytesAfterCode(uint8_t code) {
    switch (code) {
        case log_PlayerJoined:     return -1;  /* 5 + pstr */
        case log_PlayerQuit:       return 1;
        case log_PlayerLocation:   return 5;
        case log_LgmLocation:      return 4;
        case log_MapChange:        return 3;
        case log_Shell:            return 4;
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
        case log_SoundManDie:      return 2;
        case log_MessageServer:    return -1;  /* 0 + pstr */
        case log_MessageAll:       return -1;  /* 1 + pstr */
        case log_MessagePlayers:   return -1;  /* 2 + pstr */
        case log_ChangeName:       return -1;  /* 1 + pstr */
        case log_AllyRequest:      return 2;
        case log_AllyAccept:       return 2;
        case log_AllyLeave:        return 1;
        case log_BaseSetOwner:     return 3;
        case log_BaseSetStock:     return 4;
        case log_PillSetOwner:     return 3;
        case log_PillSetHealth:    return 2;   /* index, armour */
        case log_PillSetPlace:     return 3;
        case log_PillSetInTank:    return 1;
        case log_SaveMap:          return 0;
        case log_LostMan:          return 1;
        case log_KillPlayer:       return 2;
        case log_PlayerRejoin:     return 1;
        case log_PlayerLeaving:    return 1;
        case log_PlayerDied:       return 1;
        case log_LobbyEnter:       return 0;
        case log_LobbyExit:        return 0;
        case log_PlayerReady:      return 1;
        case log_PlayerUnready:    return 1;
        case log_TeamSet:          return 2;
        case log_CountdownStart:   return 0;
        case log_CountdownCancel:  return 0;
        case log_MapSkipVote:      return 1;
        case log_MapSkipApplied:   return -1;  /* 0 + pstr */
        case log_BalanceApplied:   return 0;
        case log_GameVoteStart:    return 3;
        case log_GameVoteCast:     return 3;
        case log_GameVoteEnd:      return 2;
        case log_GameSettings:     return -1;  /* 0 + pstr */
        case log_Ping:             return 6;   /* sender, kind, x (BE u16), y (BE u16) */
        case log_TankSetStock:     return 5;   /* player, shells, mines, armour, trees */
        case log_MapName:          return -1;  /* 0 + pstr */
        case log_PlayerAccount:    return 2;   /* player, account flags */
        case log_PlayerLag:        return 4;   /* player, RTT (BE u16), rewind */
        case log_OverrunStats:     return -3;  /* 44 + 13 a bot, checked below */
        case log_SlowTick:         return SLOW_TICK_RECORD_BYTES;
        case log_BotHostData:      return -4;  /* by kind, checked below */
        case log_BuilderCheck:     return BUILDER_CHECK_RECORD_BYTES;
        case log_Pause:            return PAUSE_RECORD_BYTES;
        case log_Resume:           return RESUME_RECORD_BYTES;
        default:                   return -2;  /* unknown */
    }
}

static int variableEventPrefixBytes(uint8_t code) {
    switch (code) {
        case log_PlayerJoined:    return 5;
        case log_MessageServer:   return 0;
        case log_MessageAll:      return 1;
        case log_MessagePlayers:  return 2;
        case log_ChangeName:      return 1;
        case log_MapSkipApplied:  return 0;
        case log_GameSettings:    return 0;
        case log_MapName:         return 0;
        default:                  return -1;  /* not variable */
    }
}

/* Pull a single byte from buf[pos]. The v2 stream is plaintext (no XOR).
 * Returns -1 on EOF. */
static int readByte(const uint8_t *buf, size_t len, size_t pos) {
    if (pos >= len) return -1;
    return buf[pos];
}

/* Snapshot shape decoded for tests that need to verify the lobby
 * empty-world payload sizes. Filled by decodeSnapshot in addition to
 * the usual advance-pos behaviour of skipSnapshot. */
typedef struct {
    int pillsPayloadLen;   /* raw payload length after the 1-byte size */
    int basesPayloadLen;
    int startsPayloadLen;
    int mapRunCount;       /* number of runs read, NOT counting the terminator */
    int playerStubCount;   /* number of 2-byte (not-in-use) player blocks */
    int playerFullCount;   /* number of >2-byte player blocks */
    int slot0BlockLen;     /* payload length of slot 0's block */
    uint8_t slot0Block[256]; /* slot 0's block payload, for a field-by-field walk */
} snapshotShape;

/* Decode the snapshot at *pos, advancing *pos past it. Fills *shape with
 * the per-section sizes so the caller can assert on the lobby shape. The
 * snapshot body is NOT per-event length-framed; it is parsed exactly as in
 * v1, only without the XOR de-obfuscation. */
static bool decodeSnapshot(const uint8_t *buf, size_t len, size_t *pos,
                           snapshotShape *shape) {
    size_t p = *pos;
    int n;
    memset(shape, 0, sizeof(*shape));
    if (p + 8 > len) return false;
    p += 8;                                      /* startDelay + timeLimit */
    if ((n = readByte(buf, len, p)) < 0) return false;
    shape->pillsPayloadLen = n;
    p += 1 + (size_t)n;
    if ((n = readByte(buf, len, p)) < 0) return false;
    shape->basesPayloadLen = n;
    p += 1 + (size_t)n;
    if ((n = readByte(buf, len, p)) < 0) return false;
    shape->startsPayloadLen = n;
    p += 1 + (size_t)n;
    while (1) {
        if (p + 4 > len) return false;
        int dlen = readByte(buf, len, p);
        int y    = readByte(buf, len, p + 1);
        int sx   = readByte(buf, len, p + 2);
        int ex   = readByte(buf, len, p + 3);
        p += 4;
        if (dlen == 4 && y == 255 && sx == 255 && ex == 255) break;
        if (dlen < 4) return false;
        p += (size_t)(dlen - 4);
        shape->mapRunCount++;
    }
    for (int i = 0; i < MAX_TANKS; i++) {
        if ((n = readByte(buf, len, p)) < 0) return false;
        if (n == 2) shape->playerStubCount++;
        else        shape->playerFullCount++;
        if (i == 0) {
            if (p + 1 + (size_t)n > len) return false;
            shape->slot0BlockLen = n;
            memcpy(shape->slot0Block, buf + p + 1, (size_t)n);
        }
        p += 1 + (size_t)n;
    }
    *pos = p;
    return true;
}

/* Skip a full snapshot body (post-marker), updating pos in place.
 * Returns false on short read or malformed map-run terminator. The body
 * is plaintext and not length-framed — same shape as v1, minus the XOR. */
static bool skipSnapshot(const uint8_t *buf, size_t len, size_t *pos) {
    size_t p = *pos;
    if (p + 8 > len) return false;
    p += 8;                                      /* startDelay + timeLimit */
    int n;
    /* pills */
    if ((n = readByte(buf, len, p)) < 0) return false;
    p += 1 + (size_t)n;
    /* bases */
    if ((n = readByte(buf, len, p)) < 0) return false;
    p += 1 + (size_t)n;
    /* starts */
    if ((n = readByte(buf, len, p)) < 0) return false;
    p += 1 + (size_t)n;
    /* map runs until terminator (datalen=4, y=255, sx=255, ex=255) */
    while (1) {
        if (p + 4 > len) return false;
        int dlen = readByte(buf, len, p);
        int y    = readByte(buf, len, p + 1);
        int sx   = readByte(buf, len, p + 2);
        int ex   = readByte(buf, len, p + 3);
        p += 4;
        if (dlen == 4 && y == 255 && sx == 255 && ex == 255) break;
        if (dlen < 4) return false;
        p += (size_t)(dlen - 4);
    }
    /* 16 players */
    for (int i = 0; i < MAX_TANKS; i++) {
        if ((n = readByte(buf, len, p)) < 0) return false;
        p += 1 + (size_t)n;
    }
    *pos = p;
    return true;
}

/* Optional payload capture for walkLog. Set `code` to the event whose bytes
 * the caller wants; the walker copies the payload of the first event with
 * that code into `bytes` and records the length. `len` stays -1 when no such
 * event was seen, or when the payload is longer than `bytes`. */
typedef struct {
    uint8_t code;
    uint8_t bytes[1024]; /* a log_OverrunStats record is up to
                          * OVERRUN_RECORD_MAX_BYTES (781) */
    int     len;
} eventPayloadCapture;

/* Walk the buffer from `startPos` (which must point at the first
 * outer byte AFTER the initial logStart header) and fill `eventCodes`
 * with every event code decoded in order. `capture` is optional (NULL to
 * skip) and grabs one event's payload bytes for callers that assert on the
 * payload as well as the framing. Returns 0 on a clean
 * LOG_QUIT terminator; -N on the first failure (N indicating which
 * stage broke, useful for human eyeballing on test failure).
 *
 * v2 stream: plaintext (no XOR). The outer markers (QUIT / NOEVENTS /
 * NOEVENTS_LONG / SNAPSHOT / EVENT / EVENT_LONG) are unframed, exactly as
 * before. Inside an EVENT block each record is [type][u16 BE payload len]
 * [payload]; the length field alone drives the advance, and the per-type
 * table is used as a cross-check that the framed length matches the payload
 * the writer's switch produces for known types.
 *
 * A log_PlayerAccount is checked and can be captured like the others, but is
 * left out of `eventCodes`: the log writes one itself for every seated
 * player, and the cases here list the events they add. */
/* When true, walkLog skips an event the table does not know by its framed
 * length, as the reader does, instead of failing. For a test that walks a
 * whole recorded round, which holds events this file has no table entry for. */
static bool walkAllowUnknown = false;

static int walkLog(const uint8_t *buf, size_t len, size_t startPos,
                   uint8_t *eventCodes, int *outEventCount, int maxCodes,
                   int *outSnapshotCount, eventPayloadCapture *capture) {
    size_t pos = startPos;
    int ec = 0;
    int sc = 0;
    while (pos < len) {
        int code = readByte(buf, len, pos); pos++;
        if (code < 0) return -1;
        if (code == LOG_QUIT) {
            *outEventCount    = ec;
            *outSnapshotCount = sc;
            return 0;
        } else if (code == LOG_NOEVENTS) {
            if (readByte(buf, len, pos) < 0) return -2;
            pos += 1;
        } else if (code == LOG_NOEVENTS_LONG) {
            if (pos + 2 > len) return -2;
            pos += 2;
        } else if (code == LOG_EVENT_SNAPSHOT) {
            if (!skipSnapshot(buf, len, &pos)) return -3;
            sc++;
        } else if (code == LOG_EVENT || code == LOG_EVENT_LONG) {
            int n;
            if (code == LOG_EVENT) {
                n = readByte(buf, len, pos); pos += 1;
                if (n < 0) return -4;
            } else {
                if (pos + 2 > len) return -4;
                /* htons in writer; reader reverses with ntohs. The on-disk
                 * order is data[1]=low(N), data[2]=high(N), so the decoded
                 * count is (lo << 8) | hi to mirror the reader. */
                uint8_t hi = buf[pos];
                uint8_t lo = buf[pos+1];
                n = (lo << 8) | hi;
                pos += 2;
            }
            for (int i = 0; i < n; i++) {
                int ev = readByte(buf, len, pos);
                if (ev < 0) return -5;
                if (pos + 3 > len) return -5;          /* type + u16 len */
                int plen = (buf[pos+1] << 8) | buf[pos+2];  /* u16 BE payload len */
                size_t payloadStart = pos + 3;
                if (payloadStart + (size_t)plen > len) return -7;

                /* Cross-check the framed length against the per-type table. */
                int fixed = eventFixedBytesAfterCode((uint8_t)ev);
                if (fixed == -2) {
                    if (!walkAllowUnknown) return -6;  /* unknown event type */
                    /* else trust the framed length, as the reader does */
                } else if (fixed == -3) {
                    /* log_OverrunStats: the fixed part, then the bots its
                     * count byte says; version 2 adds the host bytes and
                     * the host table after them. */
                    int base;
                    if (plen < OVERRUN_RECORD_HEAD_BYTES) return -13;
                    base = OVERRUN_RECORD_HEAD_BYTES +
                           buf[payloadStart + OVERRUN_RECORD_HEAD_BYTES - 1] *
                               OVERRUN_RECORD_BOT_BYTES;
                    if (buf[payloadStart] < 2 ? plen != base : plen < base + 1) {
                        return -13;                    /* length disagrees */
                    }
                } else if (fixed == -4) {
                    /* log_BotHostData: its kind's fields must be there. */
                    BotHostRecord bhr;
                    if (!botHostRecordDecode(buf + payloadStart, plen, &bhr)) {
                        return -14;
                    }
                } else if (fixed >= 0) {
                    if (plen != fixed) return -7;      /* length disagrees */
                } else {
                    int pref = variableEventPrefixBytes((uint8_t)ev);
                    if (pref < 0) return -8;
                    if (payloadStart + (size_t)pref >= len) return -9;
                    int strLen = buf[payloadStart + (size_t)pref]; /* pstr len byte */
                    if (pref + 1 + strLen != plen) return -10;     /* length disagrees */
                }

                if (capture != NULL && capture->len < 0 &&
                    (uint8_t)ev == capture->code &&
                    (size_t)plen <= sizeof(capture->bytes)) {
                    memcpy(capture->bytes, buf + payloadStart, (size_t)plen);
                    capture->len = plen;
                }

                pos = payloadStart + (size_t)plen;
                if (ev != log_PlayerAccount && ec < maxCodes) {
                    eventCodes[ec++] = (uint8_t)ev;
                }
            }
        } else {
            return -11;
        }
    }
    return -12;  /* hit EOF without LOG_QUIT */
}

/* -------- Test-side zip extraction (uses minizip's unz API) -------- */

/* Reads the inner "log.dat" out of `wbvPath` into `*outBuf` / `*outLen`
 * (caller frees). Returns false on any error. Shared with test_stream_load.c
 * (prototype in test_harness.h). */
bool extractLogDat(const char *wbvPath, uint8_t **outBuf, size_t *outLen) {
    unzFile uf = unzOpen(wbvPath);
    if (uf == NULL) return false;
    if (unzGoToFirstFile(uf) != UNZ_OK) { unzClose(uf); return false; }
    unz_file_info info;
    if (unzGetCurrentFileInfo(uf, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK) {
        unzClose(uf); return false;
    }
    if (unzOpenCurrentFile(uf) != UNZ_OK) { unzClose(uf); return false; }
    size_t total = (size_t)info.uncompressed_size;
    uint8_t *buf = (uint8_t *)malloc(total ? total : 1);
    if (buf == NULL) { unzCloseCurrentFile(uf); unzClose(uf); return false; }
    size_t got = 0;
    while (got < total) {
        int chunk = unzReadCurrentFile(uf, buf + got, (unsigned int)(total - got));
        if (chunk <= 0) break;
        got += (size_t)chunk;
    }
    unzCloseCurrentFile(uf);
    unzClose(uf);
    if (got != total) { free(buf); return false; }
    *outBuf = buf;
    *outLen = got;
    return true;
}

/* Locate the start of the outer block stream by walking the logStart
 * header layout: WBOLOMOV(8) + ver(1) + mapname(1+N) + game(8) +
 * addr(4) + port(2) + time(4) + wbnkey(32). Sets *outBlockStart and
 * *outVersion (the format version byte; v2 streams are plaintext). */
static bool locateSnapshotMarker(const uint8_t *buf, size_t len,
                                 size_t *outBlockStart, uint8_t *outVersion) {
    if (len < 8 || memcmp(buf, "WBOLOMOV", 8) != 0) return false;
    uint8_t version = buf[8];
    size_t pos = 8 + 1;            /* magic + version */
    if (pos >= len) return false;
    pos += 1 + buf[pos];           /* mapname pstr */
    pos += 8;                      /* game info */
    pos += 4;                      /* server addr */
    pos += 2;                      /* port */
    pos += 4 + 32;                 /* time + WBN key */
    if (pos >= len) return false;
    *outBlockStart = pos;
    *outVersion    = version;
    return true;
}

/* -------- The actual tests -------- */

/* Build a temp path in the current working directory. Caller is
 * responsible for unlink/remove on entry and exit so leftover files
 * from a failed previous run don't pollute the test. */
static void mkTempPath(char *out, size_t outSz, const char *tag) {
    snprintf(out, outSz, "test_log_roundtrip_%s.wbv", tag);
}

/* Common bring-up: build a sim, start a log, register at least one
 * tick so logOwnerThread pins to the current (test) thread. */
static ServerSim *startTestLog(const char *fname) {
    ServerSim *sim = ut_make_running_sim("Tester");
    if (!sim) return NULL;
    logCreate();
    if (!logStart((char *)fname, sim, /*ai*/0, /*maxPlayers*/MAX_TANKS,
                  /*usePassword*/FALSE)) {
        logDestroy();
        serverSimDestroy(sim);
        return NULL;
    }
    /* First tick pins logOwnerThread to this thread (matches production
     * — owner check is otherwise a no-op when owner is still 0). */
    logWriteTick();
    return sim;
}

int run_log_roundtrip_basic(void) {
    char fname[64];
    /* A settings blob with nothing left at a default, so a field that is
       mis-sized, reordered or byte-swapped on the way out shows up as a
       mismatch rather than matching by luck. The bytes are the wire form and
       are not checked for sense — the policy byte sets classic mode alongside
       policies the server would override, which is exactly the sort of value
       a byte-for-byte round trip has to carry unchanged. */
    static const uint8_t wantSettings[17] = {
        0xF6,               /* pill decay, base key, ally off, classic, trees */
        0x00, 0x2D,         /* pill decay 45s */
        0x01, 0x2C,         /* base decay 300s */
        0x00, 0x05,         /* ally decay 5s */
        0x03,               /* gameStrictTournament */
        0x02,               /* aiYesAdvantage */
        0x2A,               /* time limit + ranked + allow new players */
        0x00, 0x1E,         /* 30 minutes */
        0x0A, 0x41,         /* lock mask low half, bits 0/6/9/11 */
        0x80, 0x01,         /* lock mask high half, bits 16 and 31 */
        0x01                /* settings flags: smart pings banned */
    };
    char settingsBlob[18];

    settingsBlob[0] = (char)sizeof(wantSettings);
    memcpy(settingsBlob + 1, wantSettings, sizeof(wantSettings));

    mkTempPath(fname, sizeof(fname), "basic");
    remove(fname);

    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    /* Fire a small but varied event sequence. Each logAddEvent
     * appends to logMem; logWriteTick flushes it as a LOG_EVENT block. */
    logAddEvent(log_LobbyEnter,      0, 0, 0, 0, 0, NULL);
    logAddEvent(log_CountdownStart,  0, 0, 0, 0, 0, NULL);
    logAddEvent(log_BalanceApplied,  0, 0, 0, 0, 0, NULL);
    logWriteTick();

    logAddEvent(log_LobbyExit,       0, 0, 0, 0, 0, NULL);
    logAddEvent(log_BaseSetOwner,    2, 5, 1, 0, 0, NULL);
    logAddEvent(log_PillSetHealth,   3 /* pillNum */, 10 /* armour */,
                                     0, 0, 0, NULL);
    logAddEvent(log_Shell,           42, 64, 0x42, 3, 0, NULL);
    logAddEvent(log_GameSettings,    0, 0, 0, 0, 0, settingsBlob);
    logWriteTick();

    logStop();
    logDestroy();
    serverSimDestroy(sim);

    /* Read it back and walk it. */
    uint8_t *buf = NULL;
    size_t   len = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &len), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, len, &blockStart, &version),
                  "header parse failed");
    UT_ASSERT_MSG(version == LOG_VERSION, "log version = %d (want %d)",
                  version, LOG_VERSION);

    uint8_t got[64];
    int     nGot      = 0;
    int     nSnap     = 0;
    eventPayloadCapture settings;
    settings.code = log_GameSettings;
    settings.len  = -1;
    int     rc        = walkLog(buf, len, blockStart,
                                got, &nGot, (int)sizeof(got), &nSnap,
                                &settings);
    free(buf);
    remove(fname);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    /* Must have seen the initial snapshot from logStart. */
    UT_ASSERT_MSG(nSnap >= 1, "expected initial snapshot, saw %d", nSnap);

    /* All eight events we fired must come back in order. */
    UT_ASSERT_MSG(nGot == 8, "expected 8 events, got %d", nGot);
    UT_ASSERT(got[0] == log_LobbyEnter);
    UT_ASSERT(got[1] == log_CountdownStart);
    UT_ASSERT(got[2] == log_BalanceApplied);
    UT_ASSERT(got[3] == log_LobbyExit);
    UT_ASSERT(got[4] == log_BaseSetOwner);
    UT_ASSERT(got[5] == log_PillSetHealth);
    UT_ASSERT(got[6] == log_Shell);
    UT_ASSERT(got[7] == log_GameSettings);

    /* The settings blob is binary and full of 0x00 bytes, so framing alone
       is not enough — all seventeen bytes have to come back untouched. */
    UT_ASSERT_MSG(settings.len == (int)sizeof(wantSettings) + 1,
                  "settings payload len = %d (want %d)",
                  settings.len, (int)sizeof(wantSettings) + 1);
    UT_ASSERT_MSG(settings.bytes[0] == (uint8_t)sizeof(wantSettings),
                  "settings length byte = %d (want %d)",
                  settings.bytes[0], (int)sizeof(wantSettings));
    for (int i = 0; i < (int)sizeof(wantSettings); i++) {
        UT_ASSERT_MSG(settings.bytes[i + 1] == wantSettings[i],
                      "settings byte %d = 0x%02X (want 0x%02X)",
                      i, (unsigned)settings.bytes[i + 1],
                      (unsigned)wantSettings[i]);
    }
    return 0;
}

/* log_Ping carries a sub-map-square position, so its two coordinates are
 * big-endian u16 rather than the map bytes most world events use. The six
 * payload bytes have to come back in that exact order, or the replay draws
 * the marker somewhere the sender never clicked. */
int run_log_roundtrip_ping(void) {
    char fname[64];
    /* Values chosen so a byte swap, a truncation to 8 bits or a swapped
       coordinate pair all show up as a mismatch rather than matching by
       luck: every byte is distinct and none is zero. */
    const uint8_t wantSender = 3;
    const uint8_t wantKind   = PING_KIND_ON_MY_WAY;
    const uint16_t wantX     = 0x1234;
    const uint16_t wantY     = 0xABCD;

    mkTempPath(fname, sizeof(fname), "ping");
    remove(fname);

    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    /* The same call the dispatcher makes: the x halves ride opt3/opt4 and
       the whole y rides short1. */
    logAddEvent(log_Ping, wantSender, wantKind,
                (BYTE)(wantX >> 8), (BYTE)(wantX & 0xFF), wantY, NULL);
    logWriteTick();

    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   len = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &len), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, len, &blockStart, &version),
                  "header parse failed");

    uint8_t got[8];
    int     nGot  = 0;
    int     nSnap = 0;
    eventPayloadCapture ping;
    ping.code = log_Ping;
    ping.len  = -1;
    int rc = walkLog(buf, len, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &ping);
    free(buf);
    remove(fname);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(nGot == 1, "expected 1 event, got %d", nGot);
    UT_ASSERT(got[0] == log_Ping);
    UT_ASSERT_MSG(ping.len == 6, "ping payload len = %d (want 6)", ping.len);
    UT_ASSERT_MSG(ping.bytes[0] == wantSender, "sender = %d", ping.bytes[0]);
    UT_ASSERT_MSG(ping.bytes[1] == wantKind,   "kind = %d", ping.bytes[1]);
    UT_ASSERT_MSG(((ping.bytes[2] << 8) | ping.bytes[3]) == wantX,
                  "worldX = 0x%02X%02X", ping.bytes[2], ping.bytes[3]);
    UT_ASSERT_MSG(((ping.bytes[4] << 8) | ping.bytes[5]) == wantY,
                  "worldY = 0x%02X%02X", ping.bytes[4], ping.bytes[5]);
    return 0;
}

/* The specific scenario that triggered the original snapshot-key
 * desync bug: queue events in a tick, fire logWriteSnapshot (which
 * flushes the queued events via logWriteEvents but historically did
 * NOT re-sync logOldKey to logKey), then fire more events. If the
 * fix at log.c logWriteSnapshot ever regresses, the events after the
 * snapshot will decode as garbage and walkLog will fail. */
int run_log_roundtrip_snapshot_keeps_chain_synced(void) {
    char fname[64];
    mkTempPath(fname, sizeof(fname), "snapsync");
    remove(fname);

    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    /* Queue several events (mixed types so logKey rotates through
     * different values before the snapshot). */
    logAddEvent(log_BaseSetOwner,   1, 3, 1, 0, 0, NULL);
    logAddEvent(log_PillSetHealth,  2, 1, 0, 0, 0, NULL);
    logAddEvent(log_Shell,          10, 20, 0x33, 1, 0, NULL);

    /* Fire a snapshot WITH the events still in logMem. This is the
     * key-sync hotspot. */
    logWriteSnapshot(sim, FALSE);

    /* More events after the snapshot — if the key chain desyncs the
     * walker will fail on one of these. */
    logAddEvent(log_LobbyEnter,     0, 0, 0, 0, 0, NULL);
    logAddEvent(log_BalanceApplied, 0, 0, 0, 0, 0, NULL);
    logAddEvent(log_CountdownStart, 0, 0, 0, 0, 0, NULL);
    logAddEvent(log_LobbyExit,      0, 0, 0, 0, 0, NULL);
    logWriteTick();

    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   len = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &len), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, len, &blockStart, &version),
                  "header parse failed");
    UT_ASSERT_MSG(version == LOG_VERSION, "log version = %d (want %d)",
                  version, LOG_VERSION);

    uint8_t got[64];
    int     nGot  = 0;
    int     nSnap = 0;
    int     rc = walkLog(buf, len, blockStart,
                         got, &nGot, (int)sizeof(got), &nSnap, NULL);
    free(buf);
    remove(fname);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d — events after snapshot did not round-trip",
                  rc);
    /* Initial snapshot (from logStart) + mid-stream snapshot we fired. */
    UT_ASSERT_MSG(nSnap >= 2, "expected >= 2 snapshots, saw %d", nSnap);
    UT_ASSERT_MSG(nGot == 7, "expected 7 events, got %d", nGot);
    UT_ASSERT(got[0] == log_BaseSetOwner);
    UT_ASSERT(got[1] == log_PillSetHealth);
    UT_ASSERT(got[2] == log_Shell);
    UT_ASSERT(got[3] == log_LobbyEnter);
    UT_ASSERT(got[4] == log_BalanceApplied);
    UT_ASSERT(got[5] == log_CountdownStart);
    UT_ASSERT(got[6] == log_LobbyExit);
    return 0;
}

/* Lobby-mode snapshot must be the empty-world shape: a 0-pill, 0-base,
 * 0-start payload (each 1 byte long: just the count=0), a single
 * deep-sea terminator run (no body runs), and 16 2-byte not-in-use
 * player stubs. Asserting the shape catches future regressions where
 * the snapshot writer accidentally falls back to the real-world path
 * while lobby mode is on. */
int run_log_roundtrip_lobby_snapshot_is_empty_world(void) {
    char fname[64];
    mkTempPath(fname, sizeof(fname), "lobbysnap");
    remove(fname);

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    logCreate();
    logSetLobbyMode(TRUE);
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE),
                  "logStart failed");
    logWriteTick();  /* pin owner thread */

    /* Fire one lobby-allowed event so we exercise the tick flush
     * after the opening snapshot — easier to spot mis-alignment. */
    logAddEvent(log_LobbyEnter, 0, 0, 0, 0, 0, NULL);
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");
    UT_ASSERT_MSG(version == LOG_VERSION, "log version = %d (want %d)",
                  version, LOG_VERSION);

    /* The first outer byte at blockStart is the snapshot marker
     * (LOG_EVENT_SNAPSHOT), plaintext in v2. Consume it then decode. */
    size_t pos = blockStart;
    int code = readByte(buf, blen, pos);
    pos++;
    UT_ASSERT_MSG(code == LOG_EVENT_SNAPSHOT,
                  "expected initial snapshot marker, got %d", code);

    snapshotShape shape;
    UT_ASSERT_MSG(decodeSnapshot(buf, blen, &pos, &shape),
                  "decodeSnapshot failed on lobby snapshot");
    free(buf);
    remove(fname);

    UT_ASSERT_MSG(shape.pillsPayloadLen  == 1,
                  "lobby pills payload len = %d (want 1)",
                  shape.pillsPayloadLen);
    UT_ASSERT_MSG(shape.basesPayloadLen  == 1,
                  "lobby bases payload len = %d (want 1)",
                  shape.basesPayloadLen);
    UT_ASSERT_MSG(shape.startsPayloadLen == 1,
                  "lobby starts payload len = %d (want 1)",
                  shape.startsPayloadLen);
    UT_ASSERT_MSG(shape.mapRunCount      == 0,
                  "lobby map run count = %d (want 0, terminator only)",
                  shape.mapRunCount);
    UT_ASSERT_MSG(shape.playerStubCount  == MAX_TANKS,
                  "lobby player stub count = %d (want %d)",
                  shape.playerStubCount, MAX_TANKS);
    UT_ASSERT_MSG(shape.playerFullCount  == 0,
                  "lobby player full count = %d (want 0)",
                  shape.playerFullCount);
    return 0;
}

/* In lobby mode, logAddEvent must drop world-mutation opcodes
 * (MapChange, PillSet*, BaseSet*, Shell, Sound*, etc.) so the lobby
 * segment doesn't get polluted with deltas against the deep-sea base
 * world. Lobby-flow events (LobbyEnter/Exit, joins, ready, countdown,
 * team, alliance, chat) must pass through. After clearing the flag,
 * world events resume being written. */
int run_log_roundtrip_lobby_mode_drops_world_events(void) {
    char fname[64];
    mkTempPath(fname, sizeof(fname), "lobbydrop");
    remove(fname);

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    logCreate();
    logSetLobbyMode(TRUE);
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE),
                  "logStart failed");
    logWriteTick();

    /* Lobby segment — mix allowed events with world-mutation events.
     * Only the allowed events should survive the gate. */
    logAddEvent(log_LobbyEnter,     0, 0, 0, 0, 0, NULL);
    logAddEvent(log_MapChange,      10, 20, 5, 0, 0, NULL);    /* dropped */
    logAddEvent(log_TeamSet,        2, 1, 0, 0, 0, NULL);
    logAddEvent(log_PillSetHealth,  2, 1, 0, 0, 0, NULL);   /* dropped */
    logAddEvent(log_CountdownStart, 0, 0, 0, 0, 0, NULL);
    logAddEvent(log_Shell,          42, 64, 0x42, 3, 0, NULL); /* dropped */
    logAddEvent(log_AllyAccept,     1, 2, 0, 0, 0, NULL);
    logWriteTick();

    /* Game-start transition: leave lobby mode, exit lobby, run normally. */
    logSetLobbyMode(FALSE);
    logAddEvent(log_LobbyExit,      0, 0, 0, 0, 0, NULL);
    logAddEvent(log_BaseSetOwner,   3, 4, 1, 0, 0, NULL);      /* kept */
    logAddEvent(log_Shell,          50, 60, 0x33, 1, 0, NULL); /* kept */
    logWriteTick();

    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");
    UT_ASSERT_MSG(version == LOG_VERSION, "log version = %d (want %d)",
                  version, LOG_VERSION);

    uint8_t got[64];
    int     nGot      = 0;
    int     nSnap     = 0;
    int     rc        = walkLog(buf, blen, blockStart,
                                got, &nGot, (int)sizeof(got), &nSnap, NULL);
    free(buf);
    remove(fname);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(nGot == 7, "expected 7 events post-gate, got %d", nGot);
    UT_ASSERT(got[0] == log_LobbyEnter);
    UT_ASSERT(got[1] == log_TeamSet);
    UT_ASSERT(got[2] == log_CountdownStart);
    UT_ASSERT(got[3] == log_AllyAccept);
    UT_ASSERT(got[4] == log_LobbyExit);
    UT_ASSERT(got[5] == log_BaseSetOwner);
    UT_ASSERT(got[6] == log_Shell);
    return 0;
}

/* The header's map name is written when the log opens. A log that opens in
 * the lobby is started while the previous round's map is still loaded, and
 * the host chooses the round's map after that, so the header of every round
 * but a server's first named the wrong map. The round start writes
 * log_MapName with the map that is played. This drives the writer the way the
 * dedicated log does (open in lobby mode on one map, change the map, start
 * the round) and reads the file back twice: byte by byte, and through the
 * viewer. */
int run_log_roundtrip_map_name_at_round_start(void) {
    static const char kLobbyMap[] = "Oil Rigette";
    static const char kRoundMap[] = "Chew Toy 3";
    char fname[64];
    mkTempPath(fname, sizeof(fname), "mapname");
    remove(fname);

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    /* The lobby opens with the last round's map still loaded. */
    serverSimSetMapName(sim, kLobbyMap);
    logCreate();
    logSetLobbyMode(TRUE);
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE),
                  "logStart failed");
    logWriteTick();
    logAddEvent(log_LobbyEnter, 0, 0, 0, 0, 0, NULL);
    logWriteTick();

    /* The host picks another map, and the countdown ends. */
    serverSimSetMapName(sim, kRoundMap);
    logSetLobbyMode(FALSE);
    logAddEvent(log_LobbyExit, 0, 0, 0, 0, 0, NULL);
    logAddMapName(sim);
    logWriteSnapshot(sim, TRUE);
    logWriteTick();

    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    /* The header is untouched: it still names the map the log opened on.
     * That is what an old reader shows, and why the record exists. */
    UT_ASSERT_MSG(blen > 10 && buf[9] == sizeof(kLobbyMap) - 1 &&
                  memcmp(buf + 10, kLobbyMap, sizeof(kLobbyMap) - 1) == 0,
                  "the header does not name the map the log opened on");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");

    uint8_t got[16];
    int     nGot  = 0;
    int     nSnap = 0;
    eventPayloadCapture name;
    name.code = log_MapName;
    name.len  = -1;
    int rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &name);
    free(buf);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(nGot == 3, "expected 3 events, got %d", nGot);
    UT_ASSERT(got[0] == log_LobbyEnter);
    UT_ASSERT(got[1] == log_LobbyExit);
    UT_ASSERT(got[2] == log_MapName);
    UT_ASSERT_MSG(name.len == (int)sizeof(kRoundMap),
                  "log_MapName payload is %d bytes (want %d)", name.len,
                  (int)sizeof(kRoundMap));
    UT_ASSERT(name.bytes[0] == sizeof(kRoundMap) - 1);
    UT_ASSERT_MSG(memcmp(name.bytes + 1, kRoundMap, sizeof(kRoundMap) - 1) == 0,
                  "log_MapName does not carry the map the round started on");

    /* The viewer takes the record over the header. */
    ReplayWorld    *world = (ReplayWorld *)malloc(sizeof(*world));
    ReplayFileInfo  info;
    UT_ASSERT_MSG(world != NULL, "out of memory");
    bool decoded = replayHarnessDecodeFile(fname, world, &info);
    free(world);
    remove(fname);
    UT_ASSERT_MSG(decoded, "the viewer could not decode the file");
    UT_ASSERT_MSG(strcmp(info.mapName, kRoundMap) == 0,
                  "the viewer reports map '%s' (want '%s')", info.mapName,
                  kRoundMap);
    return 0;
}

/* log_PlayerLag is a fixed four-byte record: the player, the RTT as a
 * big-endian u16, and the rewind in 20 ms entries. This writes one through
 * logAddEvent the way serverSimLogTick does, reads the bytes back, and
 * checks the viewer still decodes the file. */
int run_log_roundtrip_player_lag(void) {
    char fname[64];
    mkTempPath(fname, sizeof(fname), "playerlag");
    remove(fname);

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    logCreate();
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE),
                  "logStart failed");
    logAddEvent(log_PlayerLag, 3, 7, 0, 0, 0x0123, NULL);
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");

    uint8_t got[64];
    int     nGot  = 0;
    int     nSnap = 0;
    eventPayloadCapture lag;
    lag.code = log_PlayerLag;
    lag.len  = -1;
    int rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &lag);
    free(buf);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(lag.len == 4, "log_PlayerLag payload is %d bytes (want 4)",
                  lag.len);
    UT_ASSERT_MSG(lag.bytes[0] == 3, "player byte is %u (want 3)", lag.bytes[0]);
    UT_ASSERT_MSG(lag.bytes[1] == 0x01 && lag.bytes[2] == 0x23,
                  "RTT bytes are %02x %02x (want 01 23)", lag.bytes[1],
                  lag.bytes[2]);
    UT_ASSERT_MSG(lag.bytes[3] == 7, "rewind byte is %u (want 7)", lag.bytes[3]);

    ReplayWorld    *world = (ReplayWorld *)malloc(sizeof(*world));
    ReplayFileInfo  info;
    UT_ASSERT_MSG(world != NULL, "out of memory");
    bool decoded = replayHarnessDecodeFile(fname, world, &info);
    free(world);
    remove(fname);
    UT_ASSERT_MSG(decoded, "the viewer could not decode the file");
    return 0;
}

/* A recorded round writes each player's lag on its own: the first recorded
 * tick of the round has a record for the player, with the RTT and the rewind
 * the server holds for that player. */
int run_log_roundtrip_player_lag_recorded(void) {
    ReplayHarness h;
    /* Values the sim cannot have on its own here: the harness has no client
       input, so playerPing and the rewind would both be 0, and a writer that
       always wrote zeros would pass. They are set before the recording has a
       first byte, and the first record is written at the round's first entry,
       before any input could change them. */
    const uint16_t wantRtt    = 137;
    const uint8_t  wantRewind = 6;
    memset(&h, 0, sizeof(h));
    UT_ASSERT_MSG(replayHarnessPrepare(&h, "playerLagRecorded", "Tester"),
                  "replayHarnessPrepare failed");
    h.sim->playerPing[0]          = wantRtt;
    h.sim->statLastRewindTicks[0] = wantRewind;
    UT_ASSERT_MSG(replayHarnessBeginRecording(&h),
                  "replayHarnessBeginRecording failed");
    replayHarnessTick(&h, 20);
    UT_ASSERT_MSG(replayHarnessStopRecording(&h),
                  "replayHarnessStopRecording failed");

    uint8_t *buf = NULL;
    size_t   blen = 0;
    bool extracted = extractLogDat(h.path, &buf, &blen);
    if (!extracted) {
        replayHarnessStop(&h);
    }
    UT_ASSERT_MSG(extracted, "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    bool located = locateSnapshotMarker(buf, blen, &blockStart, &version);
    uint8_t got[1024];
    int     nGot  = 0;
    int     nSnap = 0;
    int     nLag  = 0;
    int     rc    = -100;
    eventPayloadCapture lag;
    lag.code = log_PlayerLag;
    lag.len  = -1;
    if (located) {
        walkAllowUnknown = true;
        rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &lag);
        walkAllowUnknown = false;
    }
    free(buf);
    replayHarnessStop(&h);

    UT_ASSERT_MSG(located, "header parse failed");
    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    for (int i = 0; i < nGot; i++) {
        if (got[i] == log_PlayerLag) {
            nLag++;
        }
    }
    /* Twenty sim ticks are ten recorded ticks, far less than a second, and
     * nothing changes: one record. */
    UT_ASSERT_MSG(nLag == 1, "%d log_PlayerLag records (want 1)", nLag);
    UT_ASSERT_MSG(lag.len == 4, "log_PlayerLag payload is %d bytes (want 4)",
                  lag.len);
    UT_ASSERT_MSG(lag.bytes[0] == 0, "player byte is %u (want 0)", lag.bytes[0]);
    UT_ASSERT_MSG(((lag.bytes[1] << 8) | lag.bytes[2]) == wantRtt,
                  "RTT is %d (want %u)", (lag.bytes[1] << 8) | lag.bytes[2],
                  (unsigned)wantRtt);
    UT_ASSERT_MSG(lag.bytes[3] == wantRewind, "rewind is %u (want %u)",
                  lag.bytes[3], (unsigned)wantRewind);
    return 0;
}

/* log_OverrunStats: a length-prefixed record of the server's timing and each
 * bot's overruns (overrun_record.h). This writes one through logAddEvent the
 * way serverSimLogOverrunStats does, reads the bytes back, checks they are
 * the encoded bytes and decode to the same record, and checks the viewer
 * still decodes the file. */
int run_log_roundtrip_overrun_stats(void) {
    char fname[64];
    OverrunRecord rec;
    OverrunRecord back;
    uint8_t payload[OVERRUN_RECORD_MAX_BYTES];
    int len;

    mkTempPath(fname, sizeof(fname), "overrunstats");
    remove(fname);

    memset(&rec, 0, sizeof(rec));
    rec.flags = OVERRUN_RECORD_FLAG_BOTS;
    rec.roundFrames = 3000u;
    rec.tickLast = 52;
    rec.tickEwma = 41;
    rec.tickPeak = 1873;
    rec.ticksOverBudget = 7;
    rec.budgetMs = 20;
    rec.simLast = 30;
    rec.simEwma = 28;
    rec.workers = 4;
    rec.activeBots = 3;
    rec.targetPerBot = 80;
    rec.brainLast = 90;
    rec.brainEwma = 85;
    rec.brainPeak = 412;
    rec.prepLast = 6;
    rec.prepEwma = 5;
    rec.totalOverruns = 70000u;
    rec.totalThinks = 0x01020304u;
    rec.botCount = 3;
    for (int i = 0; i < 3; i++) {
        rec.bots[i].player = (uint8_t)(2 + i * 4);
        rec.bots[i].last = (uint16_t)(10 + i);
        rec.bots[i].peak = (uint16_t)(300 + i);
        rec.bots[i].overruns = (uint32_t)(i * 1000);
        rec.bots[i].thinks = 90000u + (uint32_t)i;
    }
    len = overrunRecordEncode(&rec, payload, (int)sizeof(payload));
    /* Version 2: the bots, one host byte each (all on the server here) and
     * an empty host table. */
    UT_ASSERT_MSG(len == OVERRUN_RECORD_HEAD_BYTES + 3 * OVERRUN_RECORD_BOT_BYTES + 3 + 1,
                  "encoded %d bytes", len);
    /* Big-endian fields where the layout puts them. */
    UT_ASSERT(payload[0] == OVERRUN_RECORD_VERSION && payload[1] == OVERRUN_RECORD_FLAG_BOTS);
    UT_ASSERT(payload[2] == 0 && payload[3] == 0 && payload[4] == 0x0B && payload[5] == 0xB8);
    UT_ASSERT(payload[10] == 0x07 && payload[11] == 0x51);           /* tick peak 1873 */
    UT_ASSERT(payload[39] == 1 && payload[40] == 2 && payload[41] == 3 && payload[42] == 4);
    UT_ASSERT(payload[43] == 3 && payload[44] == 2);                 /* count, player */
    /* A buffer too small gets nothing; a short record does not decode. */
    UT_ASSERT(overrunRecordEncode(&rec, payload, len - 1) == 0);
    UT_ASSERT(!overrunRecordDecode(payload, OVERRUN_RECORD_HEAD_BYTES - 1, &back));
    /* A count past the bytes there keeps the bots that are there. */
    UT_ASSERT(overrunRecordDecode(payload,
                                  OVERRUN_RECORD_HEAD_BYTES + 2 * OVERRUN_RECORD_BOT_BYTES + 5,
                                  &back));
    UT_ASSERT(back.botCount == 2);
    UT_ASSERT(back.bots[0].host == OVERRUN_RECORD_HOST_NONE);

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    logSetStopHook(NULL);
    logCreate();
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE),
                  "logStart failed");
    logAddEvent(log_OverrunStats, 0, 0, 0, 0, (unsigned short)len, (char *)payload);
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");

    uint8_t got[64];
    int     nGot  = 0;
    int     nSnap = 0;
    eventPayloadCapture cap;
    cap.code = log_OverrunStats;
    cap.len  = -1;
    int rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &cap);
    free(buf);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(cap.len == len, "log_OverrunStats payload is %d bytes (want %d)",
                  cap.len, len);
    UT_ASSERT_MSG(memcmp(cap.bytes, payload, (size_t)len) == 0,
                  "the written bytes differ from the encoded ones");
    UT_ASSERT(overrunRecordDecode(cap.bytes, cap.len, &back));
    rec.version = OVERRUN_RECORD_VERSION;
    UT_ASSERT_MSG(memcmp(&back, &rec, sizeof(rec)) == 0,
                  "the decoded record differs from the one written");

    ReplayWorld    *world = (ReplayWorld *)malloc(sizeof(*world));
    ReplayFileInfo  info;
    UT_ASSERT_MSG(world != NULL, "out of memory");
    bool decoded = replayHarnessDecodeFile(fname, world, &info);
    free(world);
    remove(fname);
    UT_ASSERT_MSG(decoded, "the viewer could not decode the file");
    return 0;
}

/* log_BuilderCheck: what the server tested when a shell's blast came near a
 * builder (builder_check_record.h). This encodes a record, checks the bytes
 * are where the layout puts them, writes it through logAddEvent as shells.c
 * does, reads the bytes back, checks they decode to the same record, and
 * checks the viewer still decodes the file. */
int run_log_roundtrip_builder_check(void) {
    char fname[64];
    BuilderCheckRecord rec;
    BuilderCheckRecord back;
    uint8_t payload[BUILDER_CHECK_RECORD_BYTES + 4];
    int len;

    /* The record code is fixed: 73 is left for log_BotHostData. */
    UT_ASSERT(log_BuilderCheck == 74);
    mkTempPath(fname, sizeof(fname), "buildercheck");
    remove(fname);

    memset(&rec, 0, sizeof(rec));
    rec.builder = 0;
    rec.shooter = 2;
    rec.pill = BUILDER_CHECK_NONE;
    rec.result = BUILDER_CHECK_LIVES;
    rec.flags = BUILDER_CHECK_FLAG_SOLID | BUILDER_CHECK_FLAG_REWOUND |
                BUILDER_CHECK_FLAG_SQUARE_HIT;
    rec.shape = 0;
    rec.rewind = 2;
    rec.shellRewind = 3;
    rec.blastX = 33920;
    rec.blastY = 32384;
    rec.testedX = 33888;
    rec.testedY = 32528;
    rec.presentX = 33872;
    rec.presentY = 32496;
    rec.pillRange = 0x0A00;
    len = builderCheckRecordEncode(&rec, payload, (int)sizeof(payload));
    UT_ASSERT_MSG(len == BUILDER_CHECK_RECORD_BYTES, "encoded %d bytes", len);
    UT_ASSERT(payload[0] == BUILDER_CHECK_RECORD_VERSION);
    UT_ASSERT(payload[1] == 0 && payload[2] == 2 && payload[3] == 0xFF);
    UT_ASSERT(payload[4] == BUILDER_CHECK_LIVES && payload[5] == 0x15);
    UT_ASSERT(payload[7] == 2 && payload[8] == 3);
    UT_ASSERT(payload[9] == 0x84 && payload[10] == 0x80);    /* 33920 */
    UT_ASSERT(payload[13] == 0x84 && payload[14] == 0x60);   /* 33888 */
    UT_ASSERT(payload[21] == 0x0A && payload[22] == 0x00);   /* pill_range */
    /* A buffer too small gets nothing; a short record or version 0 does not
       decode; bytes a later version adds are left alone. */
    UT_ASSERT(builderCheckRecordEncode(&rec, payload, BUILDER_CHECK_RECORD_BYTES - 1) == 0);
    UT_ASSERT(!builderCheckRecordDecode(payload, BUILDER_CHECK_RECORD_BYTES - 1, &back));
    payload[23] = 0x55;
    UT_ASSERT(builderCheckRecordDecode(payload, BUILDER_CHECK_RECORD_BYTES + 1, &back));
    payload[0] = 0;
    UT_ASSERT(!builderCheckRecordDecode(payload, len, &back));
    payload[0] = BUILDER_CHECK_RECORD_VERSION;
    /* The 3x3 squares the record is written for. */
    UT_ASSERT(builderCheckNearSquare(132, 127, 132, 126));
    UT_ASSERT(builderCheckNearSquare(131, 125, 132, 126));
    UT_ASSERT(!builderCheckNearSquare(130, 126, 132, 126));
    UT_ASSERT(!builderCheckNearSquare(132, 128, 132, 126));

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    logSetStopHook(NULL);
    logCreate();
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE),
                  "logStart failed");
    logAddEvent(log_BuilderCheck, 0, 0, 0, 0, (unsigned short)len, (char *)payload);
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");

    uint8_t got[64];
    int     nGot  = 0;
    int     nSnap = 0;
    eventPayloadCapture cap;
    cap.code = log_BuilderCheck;
    cap.len  = -1;
    int rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &cap);
    free(buf);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(cap.len == len, "log_BuilderCheck payload is %d bytes (want %d)",
                  cap.len, len);
    UT_ASSERT_MSG(memcmp(cap.bytes, payload, (size_t)len) == 0,
                  "the written bytes differ from the encoded ones");
    UT_ASSERT(builderCheckRecordDecode(cap.bytes, cap.len, &back));
    rec.version = BUILDER_CHECK_RECORD_VERSION;
    UT_ASSERT_MSG(memcmp(&back, &rec, sizeof(rec)) == 0,
                  "the decoded record differs from the one written");

    /* The shared collector the engine test uses finds the same record. */
    {
        BuilderCheckRecord all[4];
        int n = ut_logBuilderChecks(fname, all, 4);
        UT_ASSERT_MSG(n == 1, "%d log_BuilderCheck records (want 1)", n);
        UT_ASSERT(memcmp(&all[0], &rec, sizeof(rec)) == 0);
    }

    ReplayWorld    *world = (ReplayWorld *)malloc(sizeof(*world));
    ReplayFileInfo  info;
    UT_ASSERT_MSG(world != NULL, "out of memory");
    bool decoded = replayHarnessDecodeFile(fname, world, &info);
    free(world);
    remove(fname);
    UT_ASSERT_MSG(decoded, "the viewer could not decode the file");
    return 0;
}

/* Calls take with each record of a .wbv in order. Returns false when the file
 * does not read or the stream does not walk to its LOG_QUIT. */
static bool eachLogRecord(const char *wbvPath,
                          void (*take)(void *ctx, int code, const uint8_t *payload, int len),
                          void *ctx) {
    uint8_t *buf = NULL;
    size_t   len = 0, pos = 0;
    uint8_t  version = 0;
    bool     walked = false;

    if (!extractLogDat(wbvPath, &buf, &len)) return false;
    if (!locateSnapshotMarker(buf, len, &pos, &version)) {
        free(buf);
        return false;
    }
    while (pos < len) {
        int code = buf[pos++];
        if (code == LOG_QUIT) {
            walked = true;
            break;
        } else if (code == LOG_NOEVENTS) {
            pos += 1;
        } else if (code == LOG_NOEVENTS_LONG) {
            pos += 2;
        } else if (code == LOG_EVENT_SNAPSHOT) {
            if (!skipSnapshot(buf, len, &pos)) break;
        } else if (code == LOG_EVENT || code == LOG_EVENT_LONG) {
            int count, i;
            bool ok = true;
            if (code == LOG_EVENT) {
                if (pos + 1 > len) break;
                count = buf[pos];
                pos += 1;
            } else {
                if (pos + 2 > len) break;
                count = (buf[pos + 1] << 8) | buf[pos];
                pos += 2;
            }
            for (i = 0; i < count && ok; i++) {
                int ev, plen;
                if (pos + 3 > len) { ok = false; break; }
                ev = buf[pos];
                plen = (buf[pos + 1] << 8) | buf[pos + 2];
                pos += 3;
                if (pos + (size_t)plen > len) { ok = false; break; }
                take(ctx, ev, buf + pos, plen);
                pos += (size_t)plen;
            }
            if (!ok) break;
        } else {
            break;
        }
    }
    free(buf);
    return walked;
}

typedef struct {
    BuilderCheckRecord *out;
    int                 max, n;
} builderCheckList;

static void takeBuilderCheck(void *ctx, int code, const uint8_t *payload, int len) {
    builderCheckList *l = (builderCheckList *)ctx;
    if (code == log_BuilderCheck && l->n < l->max &&
        builderCheckRecordDecode(payload, len, &l->out[l->n])) {
        l->n++;
    }
}

/* Every log_BuilderCheck record in a .wbv, in order, decoded into out (up
 * to max). Returns the count, or -1 when the file does not read or the
 * stream does not walk. Shared with test_tank_blast_at_tank.c (prototype in
 * test_harness.h). */
int ut_logBuilderChecks(const char *wbvPath, BuilderCheckRecord *out, int max) {
    builderCheckList l;
    l.out = out;
    l.max = max;
    l.n   = 0;
    return eachLogRecord(wbvPath, takeBuilderCheck, &l) ? l.n : -1;
}

/* -------- log_PlayerAccount -------- */

typedef struct {
    char   *out;
    size_t  outLen;
} accountText;

static void takeAccount(void *ctx, int code, const uint8_t *payload, int len) {
    accountText *t = (accountText *)ctx;
    size_t at = strlen(t->out);
    if (code == log_PlayerAccount && len == 2) {
        snprintf(t->out + at, t->outLen - at, "%sA%d:%02x", at ? " " : "", payload[0],
                 payload[1]);
    } else if (code == log_PlayerJoined && len >= 1) {
        snprintf(t->out + at, t->outLen - at, "%sJ%d", at ? " " : "", payload[0]);
    } else if (code == log_PlayerQuit && len == 1) {
        snprintf(t->out + at, t->outLen - at, "%sQ%d", at ? " " : "", payload[0]);
    }
}

/* The joins, quits and log_PlayerAccount records of a .wbv in order, as text:
 * "J1 A1:01 Q1" is slot 1 joining, its flags 0x01, and its quit. False when
 * the file does not walk. Shared with test_reauth_result.c. */
bool ut_logAccountText(const char *wbvPath, char *out, size_t outLen) {
    accountText t;
    t.out    = out;
    t.outLen = outLen;
    out[0]   = '\0';
    return eachLogRecord(wbvPath, takeAccount, &t);
}

static void setAccountFlags(ServerSim *sim, BYTE slot, uint8_t flags) {
    playersSetClientFlags(&serverSimGetGameSim(sim)->plyrs, slot, flags);
}

/* A recording opened with three players seated, in the round: each has one
 * record, a change is one more, a seat that changes hands between two ticks
 * starts again, and what changed after the last tick is written as the file
 * closes. A second file of the same sim has everyone's flags again. */
int run_log_player_account_record(void) {
    char fname[64], got[512];
    ServerSim *sim = ut_make_running_sim("Tester");
    SpectatorRing *ring;
    SpectatorRingCursor cur;
    const uint8_t *p;
    int plen, t;
    uint32_t gt;
    bool inRing = false;

    UT_ASSERT(log_PlayerAccount == 78);
    UT_ASSERT(sim != NULL);
    mkTempPath(fname, sizeof(fname), "account");
    remove(fname);
    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    serverSimAddPlayer(sim, 1, "Signed", false);
    setAccountFlags(sim, 1, PLAYER_FLAG_WBN_VERIFIED);
    serverSimAddPlayer(sim, 2, "Robot", false);
    setAccountFlags(sim, 2, PLAYER_FLAG_BOT);

    logCreate();
    UT_ASSERT(logStart(fname, sim, 0, MAX_TANKS, FALSE));
    ring = spectatorRingCreate(1000, 100000);
    UT_ASSERT(ring != NULL);
    logSetSpectatorRing(ring, sim);
    for (t = 0; t < 3; t++) logWriteTick();

    /* Signed in while the round runs; a flag that is not an account flag
       changes nothing. */
    setAccountFlags(sim, 0, PLAYER_FLAG_WBN_VERIFIED | PLAYER_FLAG_SUPPORTER);
    logWriteTick();
    setAccountFlags(sim, 0, PLAYER_FLAG_WBN_VERIFIED);
    logWriteTick();

    /* Slot 1 changes hands between two ticks, flags the same. */
    serverSimRemovePlayer(sim, 1);
    serverSimAddPlayer(sim, 1, "Other", false);
    setAccountFlags(sim, 1, PLAYER_FLAG_WBN_VERIFIED);
    logWriteTick();

    /* In, signed in and out again between two ticks. */
    serverSimAddPlayer(sim, 3, "Brief", false);
    setAccountFlags(sim, 3, PLAYER_FLAG_WBN_VERIFIED);
    serverSimRemovePlayer(sim, 3);
    logWriteTick();

    /* After the last tick. */
    setAccountFlags(sim, 2, PLAYER_FLAG_BOT | PLAYER_FLAG_WBN_STEAM_LINKED);
    logStop();

    UT_ASSERT(spectatorRingSeekDelayed(ring, 0, &cur) == SPECTATOR_RING_OK);
    while (spectatorRingCursorNextEvents(&cur, &p, &plen, &gt)) {
        int pos = 0;
        while (p != NULL && pos + 3 <= plen) {
            if (p[pos] == log_PlayerAccount) inRing = true;
            pos += 3 + ((p[pos + 1] << 8) | p[pos + 2]);
        }
    }
    logSetSpectatorRing(NULL, NULL);
    spectatorRingDestroy(ring);
    UT_ASSERT_MSG(!inRing, "a log_PlayerAccount was given to spectators");

    UT_ASSERT(ut_logAccountText(fname, got, sizeof(got)));
    UT_ASSERT_MSG(strcmp(got, "A0:00 A1:01 A2:20 A0:01 Q1 J1 A1:01 J3 A3:01 Q3 A2:22") == 0,
                  "first file: %s", got);

    /* The next file, in the lobby: opened there, nobody has changed. */
    logSetLobbyMode(TRUE);
    UT_ASSERT(logStart(fname, sim, 0, MAX_TANKS, FALSE));
    logWriteTick();
    setAccountFlags(sim, 0, 0);
    logWriteTick();
    logStop();
    logSetLobbyMode(FALSE);
    UT_ASSERT(ut_logAccountText(fname, got, sizeof(got)));
    UT_ASSERT_MSG(strcmp(got, "A0:01 A1:01 A2:22 A0:00") == 0, "second file: %s", got);

    /* A game that is closed with its recording open: the last change is in
       the file although serverSimDestroy frees the players first. */
    UT_ASSERT(logStart(fname, sim, 0, MAX_TANKS, FALSE));
    logWriteTick();
    setAccountFlags(sim, 0, PLAYER_FLAG_WBN_VERIFIED);
    serverSimDestroy(sim);
    logDestroy();
    UT_ASSERT(ut_logAccountText(fname, got, sizeof(got)));
    remove(fname);
    UT_ASSERT_MSG(strcmp(got, "A0:00 A1:01 A2:22 A0:01") == 0, "third file: %s", got);
    return 0;
}

/* log_SlowTick: one slow server frame and its parts (slow_tick_record.h).
 * This fills a record the way serverInstanceTick does, writes it through
 * logAddEvent, reads the bytes back, checks they are the encoded bytes and
 * decode to the same record, and checks the viewer still decodes the file.
 * The record of the JonnyWar frame: tick 30498, 61 ms. */
int run_log_roundtrip_slow_tick(void) {
    char fname[64];
    SlowTickRecord rec;
    SlowTickRecord back;
    SlowTickParts parts;
    uint8_t payload[SLOW_TICK_RECORD_BYTES + 4];
    int len;

    mkTempPath(fname, sizeof(fname), "slowtick");
    remove(fname);

    parts.netRecv   = 1.04;
    parts.lockWait  = 0.0;
    parts.bots      = 4.2;
    parts.sim       = 2.0;
    parts.scenario  = 0.3;
    parts.recording = 50.0;
    parts.netSend   = 0.66;
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG, 30498u, 61.2, 61.25, 0.4, &parts);
    UT_ASSERT(rec.version == SLOW_TICK_RECORD_VERSION);
    UT_ASSERT(rec.total == 612u && rec.gap == 613u && rec.pause == 4u);
    UT_ASSERT(rec.netRecv == 10 && rec.lockWait == 0 && rec.bots == 42 &&
              rec.sim == 20 && rec.scenario == 3 && rec.recording == 500 &&
              rec.netSend == 7);
    /* other: 61.2 less 58.2 of parts. */
    UT_ASSERT_MSG(rec.other == 30, "other is %u (want 30)", (unsigned)rec.other);

    len = slowTickRecordEncode(&rec, payload, (int)sizeof(payload));
    UT_ASSERT_MSG(len == SLOW_TICK_RECORD_BYTES, "encoded %d bytes", len);
    /* Big-endian fields where the layout puts them. */
    UT_ASSERT(payload[0] == SLOW_TICK_RECORD_VERSION && payload[1] == SLOW_TICK_FLAG_LONG);
    UT_ASSERT(payload[2] == 0 && payload[3] == 0 && payload[4] == 0x77 && payload[5] == 0x22);
    UT_ASSERT(payload[6] == 0 && payload[7] == 0 && payload[8] == 0x02 && payload[9] == 0x64);
    UT_ASSERT(payload[28] == 0x01 && payload[29] == 0xF4);            /* recording 500 */
    UT_ASSERT(payload[32] == 0 && payload[33] == 30);                 /* other */
    /* A buffer too small gets nothing; a short record or version 0 does not
     * decode; bytes a later version adds are left alone. */
    UT_ASSERT(slowTickRecordEncode(&rec, payload, len - 1) == 0);
    UT_ASSERT(!slowTickRecordDecode(payload, len - 1, &back));
    memset(payload + len, 0xEE, 4);
    UT_ASSERT(slowTickRecordDecode(payload, len + 4, &back));
    UT_ASSERT(memcmp(&back, &rec, sizeof(rec)) == 0);
    payload[0] = 0;
    UT_ASSERT(!slowTickRecordDecode(payload, len, &back));
    payload[0] = SLOW_TICK_RECORD_VERSION;

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    logSetStopHook(NULL);
    logCreate();
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE),
                  "logStart failed");
    logAddEvent(log_SlowTick, 0, 0, 0, 0, (unsigned short)len, (char *)payload);
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");

    uint8_t got[64];
    int     nGot  = 0;
    int     nSnap = 0;
    eventPayloadCapture cap;
    cap.code = log_SlowTick;
    cap.len  = -1;
    int rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &cap);
    free(buf);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(cap.len == len, "log_SlowTick payload is %d bytes (want %d)",
                  cap.len, len);
    UT_ASSERT_MSG(memcmp(cap.bytes, payload, (size_t)len) == 0,
                  "the written bytes differ from the encoded ones");
    UT_ASSERT(slowTickRecordDecode(cap.bytes, cap.len, &back));
    UT_ASSERT_MSG(memcmp(&back, &rec, sizeof(rec)) == 0,
                  "the decoded record differs from the one written");

    ReplayWorld    *world = (ReplayWorld *)malloc(sizeof(*world));
    ReplayFileInfo  info;
    UT_ASSERT_MSG(world != NULL, "out of memory");
    bool decoded = replayHarnessDecodeFile(fname, world, &info);
    free(world);
    remove(fname);
    UT_ASSERT_MSG(decoded, "the viewer could not decode the file");
    return 0;
}

/* The rule for which frames get a log_SlowTick record
 * (slowTickRecordReason), the clamps of the tenths and of "other", and the
 * size the viewer's "Hide overruns under 30 ms" box compares. */
int run_slow_tick_record_rule(void) {
    SlowTickRecord rec;
    SlowTickParts parts;

    /* A frame on time: none. Exactly 20 ms is on time. */
    UT_ASSERT(slowTickRecordReason(5.0, 20.0, 15.0) == 0);
    UT_ASSERT(slowTickRecordReason(20.0, 20.0, 0.0) == 0);
    /* Long: more than 20 ms of its own. */
    UT_ASSERT(slowTickRecordReason(20.01, 20.0, 0.0) == SLOW_TICK_FLAG_LONG);
    UT_ASSERT(slowTickRecordReason(61.0, 20.0, 0.0) == SLOW_TICK_FLAG_LONG);
    /* The catch-up frame after a 61 ms frame starts at once: gap 61, pause
     * about 0. Not late: the long frame's record holds that time. */
    UT_ASSERT(slowTickRecordReason(3.0, 61.0, 0.1) == 0);
    /* A gap of exactly 40 ms is not late. */
    UT_ASSERT(slowTickRecordReason(3.0, 40.0, 37.0) == 0);
    /* Late: more than 40 ms from the start before, more than 20 ms of it
     * outside both frames. */
    UT_ASSERT(slowTickRecordReason(3.0, 80.0, 77.0) == SLOW_TICK_FLAG_LATE);
    UT_ASSERT(slowTickRecordReason(3.0, 80.0, 20.0) == 0);
    UT_ASSERT(slowTickRecordReason(30.0, 80.0, 50.0) ==
              (SLOW_TICK_FLAG_LONG | SLOW_TICK_FLAG_LATE));
    /* The server's first frame (gap 0) is never late. */
    UT_ASSERT(slowTickRecordReason(3.0, 0.0, 0.0) == 0);

    /* Tenths round, hold to a u16, and a negative time is 0. */
    UT_ASSERT(slowTickRecordTenths16(1.04) == 10 && slowTickRecordTenths16(1.06) == 11);
    UT_ASSERT(slowTickRecordTenths16(7000.0) == 65535u);
    UT_ASSERT(slowTickRecordTenths16(-3.0) == 0);
    UT_ASSERT(slowTickRecordTenths32(7000.0) == 70000u);

    /* Parts that add to more than the total: other is 0. No parts: the
     * whole total is other. */
    memset(&parts, 0, sizeof(parts));
    parts.sim = 30.0;
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG, 7u, 25.0, 20.0, 0.0, &parts);
    UT_ASSERT(rec.sim == 300 && rec.other == 0);
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG, 7u, 25.0, 20.0, 0.0, NULL);
    UT_ASSERT(rec.sim == 0 && rec.other == 250);

    /* The size: a long frame's own time, rounded to whole ms. */
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG, 7u, 29.4, 20.0, 0.0, NULL);
    UT_ASSERT_MSG(slowTickRecordSizeMs(&rec) == 29u, "size %u (want 29)",
                  (unsigned)slowTickRecordSizeMs(&rec));
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG, 7u, 61.2, 20.0, 0.0, NULL);
    UT_ASSERT(slowTickRecordSizeMs(&rec) == 61u);
    /* A late frame: the time it started after its slot when that is more:
     * gap 95 less the 20 ms slot is 75. */
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LATE, 7u, 3.0, 95.0, 92.0, NULL);
    UT_ASSERT(slowTickRecordSizeMs(&rec) == 75u);
    /* The gap counts only on a late frame. */
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG, 7u, 21.0, 95.0, 0.0, NULL);
    UT_ASSERT(slowTickRecordSizeMs(&rec) == 21u);
    return 0;
}

/* The gap and pause of the frame before (serverLifecycleSlowTickGap), and
 * serverLifecycleSlowTickForget, which serverInstanceShutdown and a
 * single-player resume call: the first frame after a pause, or of a second
 * hosted game, is not "started late" by the time no frame ran. A clock of
 * 1000 counts a second, so one count is one ms. */
int run_slow_tick_forget(void) {
    const double freq = 1000.0;
    double gap = -1.0;
    double pause = -1.0;

    serverLifecycleSlowTickForget();
    /* The first frame: no frame before. */
    serverLifecycleSlowTickGap(1000u, 1005u, freq, &gap, &pause);
    UT_ASSERT_MSG(gap == 0.0 && pause == 0.0, "first frame: gap %g pause %g", gap, pause);
    /* The next frame, on time. */
    serverLifecycleSlowTickGap(1020u, 1024u, freq, &gap, &pause);
    UT_ASSERT_MSG(gap == 20.0 && pause == 15.0, "second frame: gap %g pause %g", gap, pause);
    UT_ASSERT(slowTickRecordReason(4.0, gap, pause) == 0);
    /* A pause of 4 s with no forget: the next frame is late. */
    serverLifecycleSlowTickGap(5040u, 5043u, freq, &gap, &pause);
    UT_ASSERT_MSG(gap == 4020.0 && pause == 4016.0, "no forget: gap %g pause %g", gap, pause);
    UT_ASSERT(slowTickRecordReason(3.0, gap, pause) == SLOW_TICK_FLAG_LATE);
    /* The same pause with the forget of a resume: not late. */
    serverLifecycleSlowTickForget();
    serverLifecycleSlowTickGap(9000u, 9003u, freq, &gap, &pause);
    UT_ASSERT_MSG(gap == 0.0 && pause == 0.0, "after forget: gap %g pause %g", gap, pause);
    UT_ASSERT(slowTickRecordReason(3.0, gap, pause) == 0);
    /* And the frame after it measures from it again. */
    serverLifecycleSlowTickGap(9020u, 9022u, freq, &gap, &pause);
    UT_ASSERT_MSG(gap == 20.0 && pause == 17.0, "after forget, next: gap %g pause %g", gap, pause);
    /* A start before the end of the frame before (a clock that went back): 0. */
    serverLifecycleSlowTickGap(9010u, 9012u, freq, &gap, &pause);
    UT_ASSERT(gap == 0.0 && pause == 0.0);
    serverLifecycleSlowTickForget();
    return 0;
}

/* A frame of a paused game adds no log_SlowTick record, however slow, but
 * it is still the frame before for the next frame
 * (serverLifecycleSlowTickCheck). A paused game runs no tick, and only the
 * tick's log write empties the event buffer, so records added during a
 * pause would stay there for the whole pause. A clock of 1000 counts a
 * second, so one count is one ms. The limits (slowTickRecordReason): LONG
 * is a frame over 20 ms; LATE is a gap over 40 ms with a pause over 20 ms. */
int run_slow_tick_paused_frame_no_record(void) {
    const double freq = 1000.0;
    char fname[64];
    bool added;

    mkTempPath(fname, sizeof(fname), "slowtickpause");
    remove(fname);

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");

    logSetStopHook(NULL);
    logCreate();
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE), "logStart failed");
    UT_ASSERT(logIsRecording());

    /* The records are on by default; another test may have turned them off. */
    serverLifecycleSetSlowTickRecord(true);
    serverLifecycleSlowTickForget();

    /* 1. A normal frame, 5 ms, not paused: under the LONG limit, and the
     *    first frame (gap 0) is never late. */
    added = serverLifecycleSlowTickCheck(7u, 1000u, 1005u, freq, false, NULL);
    UT_ASSERT_MSG(!added, "frame 1 added a record");

    /* 2. 195 ms after frame 1 ends, a frame of 40 ms, paused. Over the LONG
     *    limit, and LATE too (gap 200, pause 195), but paused: no record. */
    added = serverLifecycleSlowTickCheck(7u, 1200u, 1240u, freq, true, NULL);
    UT_ASSERT_MSG(!added, "the paused frame 2 added a record");

    /* 3. 5 ms after frame 2 ends, a frame of 1 ms, not paused. Measured from
     *    frame 2: gap 45 ms, over the 40 ms gap limit, and pause 5 ms, under
     *    the 20 ms pause limit, so not LATE; 1 ms is under LONG. Had frame 2
     *    not been kept as the frame before, this frame would be measured from
     *    frame 1: gap 245 ms and pause 240 ms, LATE, and a record. */
    added = serverLifecycleSlowTickCheck(7u, 1245u, 1246u, freq, false, NULL);
    UT_ASSERT_MSG(!added, "frame 3 added a record: measured from frame 1?");

    /* 4. 20 ms after frame 3 starts, a frame of 40 ms, not paused. Gap 20 ms
     *    is under the gap limit, so not LATE; 40 ms is over LONG: a record. */
    added = serverLifecycleSlowTickCheck(7u, 1265u, 1305u, freq, false, NULL);
    UT_ASSERT_MSG(added, "the slow frame 4 added no record");

    serverLifecycleSlowTickForget();
    serverLifecycleSetSlowTickRecord(true);
    logStop();
    logDestroy();
    serverSimDestroy(sim);
    remove(fname);
    return 0;
}

/* Every log_OverrunStats record in a log, in order, and whether one is the
 * log's last event before LOG_QUIT. Returns the count, or -1 when the stream
 * does not walk. */
static int collectOverruns(const uint8_t *buf, size_t len, size_t pos,
                           OverrunRecord *out, int max, bool *lastIsOverrun) {
    int n = 0;
    bool lastWasOverrun = false;
    while (pos < len) {
        int code = buf[pos++];
        if (code == LOG_QUIT) {
            *lastIsOverrun = lastWasOverrun;
            return n;
        } else if (code == LOG_NOEVENTS) {
            pos += 1;
        } else if (code == LOG_NOEVENTS_LONG) {
            pos += 2;
        } else if (code == LOG_EVENT_SNAPSHOT) {
            if (!skipSnapshot(buf, len, &pos)) return -1;
            lastWasOverrun = false;
        } else if (code == LOG_EVENT || code == LOG_EVENT_LONG) {
            int count;
            if (code == LOG_EVENT) {
                if (pos + 1 > len) return -1;
                count = buf[pos];
                pos += 1;
            } else {
                if (pos + 2 > len) return -1;
                count = (buf[pos + 1] << 8) | buf[pos];
                pos += 2;
            }
            for (int i = 0; i < count; i++) {
                if (pos + 3 > len) return -1;
                int ev = buf[pos];
                int plen = (buf[pos + 1] << 8) | buf[pos + 2];
                pos += 3;
                if (pos + (size_t)plen > len) return -1;
                lastWasOverrun = (ev == log_OverrunStats);
                if (lastWasOverrun && n < max &&
                    overrunRecordDecode(buf + pos, plen, &out[n])) {
                    n++;
                }
                pos += (size_t)plen;
            }
        } else {
            return -1;
        }
    }
    return -1;
}

/* Records a round of the given frames, with the frame count and call the
 * server loop makes, with or without the round log's stop hook, and returns
 * its log.dat (the caller frees *buf). *reports counts the report calls,
 * *reportFrame is the frame of the last one, and *prints counts the report
 * frames that also print the console's overrun lines. */
static bool recordOverrunRound(const char *tag, bool hook, uint32_t frames,
                               uint8_t **buf, size_t *blen,
                               int *reports, uint32_t *reportFrame, int *prints) {
    ReplayHarness h;
    memset(&h, 0, sizeof(h));
    *buf = NULL;
    *blen = 0;
    *reports = 0;
    *reportFrame = 0;
    *prints = 0;
    /* The two rounds must draw the same random numbers, the tank's start
     * among them, so each begins from the same seed. Without one they share
     * whatever state the process's generator is in: unseeded it returns 0
     * every time and the two rounds match only by that accident, and after
     * any earlier test in the same process has seeded it the second round's
     * tank starts elsewhere. */
    bolo_srand(0x0E7E44u);
    if (!replayHarnessPrepare(&h, tag, "Tester")) {
        replayHarnessStop(&h);
        return false;
    }
    /* The header holds the round's start time and the first log key is its
     * low byte. Two rounds made a second apart would differ in nearly every
     * byte, so both rounds use the same start time. */
    h.sim->timeCreated = 1700000000u;
    if (!replayHarnessBeginRecording(&h)) {
        replayHarnessStop(&h);
        return false;
    }
    /* What the server's round log sets, and the round start's reset. */
    logSetStopHook(hook ? serverLifecycleLogRoundEndOverrunStats : NULL);
    serverLifecycleResetTickPeak();
    for (uint32_t frame = 1; frame <= frames; frame++) {
        /* Two sim steps a 20 ms frame, as serverInstanceTick runs them. */
        replayHarnessTick(&h, 2);
        serverLifecycleRecordTickMs(5.0);
        if (serverLifecycleCountRoundFrame()) {
            serverLifecycleReportOverrunStats(h.sim);
            (*reports)++;
            *reportFrame = frame;
            if (serverOverrunStatsDue(frame)) {
                (*prints)++;
            }
        }
    }
    bool stopped = replayHarnessStopRecording(&h);
    logSetStopHook(NULL);
    bool extracted = stopped && extractLogDat(h.path, buf, blen);
    replayHarnessStop(&h);
    remove(h.path);
    return extracted;
}

/* A recorded 3010-frame round gets a log_OverrunStats record at 0:30 and
 * 1:00 of the round (frames 1500 and 3000), from the frame count and call the
 * server loop makes, and one more with the round-end flag when the round's
 * log closes, as the log's last event. The hook adds only that entry: the
 * same round recorded without the hook has the same bytes up to its
 * LOG_QUIT. */
int run_log_roundtrip_overrun_stats_recorded(void) {
    uint8_t *offBuf = NULL;
    size_t   offLen = 0;
    int offReports = 0;
    uint32_t offFrame = 0;
    int offPrints = 0;
    bool offOk = recordOverrunRound("overrunRecordedOff", false, 3010u, &offBuf, &offLen,
                                    &offReports, &offFrame, &offPrints);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    int reports = 0;
    uint32_t reportFrame = 0;
    int prints = 0;
    bool extracted = recordOverrunRound("overrunRecorded", true, 3010u, &buf, &blen,
                                        &reports, &reportFrame, &prints);
    size_t  blockStart = 0;
    uint8_t version    = 0;
    bool located = extracted && locateSnapshotMarker(buf, blen, &blockStart, &version);
    OverrunRecord recs[8];
    bool lastIsOverrun = false;
    int n = located ? collectOverruns(buf, blen, blockStart, recs, 8, &lastIsOverrun) : -2;
    OverrunRecord offRecs[8];
    bool offLastIsOverrun = false;
    size_t offStart = 0;
    uint8_t offVersion = 0;
    bool offLocated = offOk && locateSnapshotMarker(offBuf, offLen, &offStart, &offVersion);
    int offN = offLocated ? collectOverruns(offBuf, offLen, offStart, offRecs, 8,
                                            &offLastIsOverrun) : -2;
    /* Both logs end with the two LOG_QUIT bytes. */
    bool offEnds = offOk && offLen >= 2 && offBuf[offLen - 2] == LOG_QUIT &&
                   offBuf[offLen - 1] == LOG_QUIT;
    size_t offQuit = offEnds ? offLen - 2 : 0;
    bool samePrefix = offEnds && extracted && blen > offLen &&
                      memcmp(offBuf, buf, offQuit) == 0;
    free(offBuf);
    free(buf);

    UT_ASSERT_MSG(offOk, "the round without the hook did not record");
    UT_ASSERT_MSG(extracted, "the round with the hook did not record");
    UT_ASSERT_MSG(located && offLocated, "header parse failed");
    UT_ASSERT_MSG(offEnds, "the log without the hook does not end with LOG_QUIT");
    UT_ASSERT_MSG(samePrefix,
                  "the log with the hook does not start with the bytes of the log "
                  "without it (%u bytes before LOG_QUIT, %u with the hook)",
                  (unsigned)offQuit, (unsigned)blen);
    UT_ASSERT_MSG(offReports == 2 && offFrame == 3000u && offN == 2,
                  "without the hook: %d reports, last at %u, %d records (want 2, 3000, 2)",
                  offReports, (unsigned)offFrame, offN);
    UT_ASSERT_MSG(reports == 2 && reportFrame == 3000u,
                  "%d reports, the last at frame %u (want 2, the last at 3000)",
                  reports, (unsigned)reportFrame);
    /* The console prints only at 1:00. */
    UT_ASSERT_MSG(prints == 1 && offPrints == 1, "%d and %d prints (want 1)",
                  prints, offPrints);
    UT_ASSERT_MSG(n == 3, "%d log_OverrunStats records (want 3)", n);
    UT_ASSERT_MSG(recs[0].roundFrames == 1500u &&
                  !(recs[0].flags & OVERRUN_RECORD_FLAG_ROUND_END),
                  "first record: frames %u flags %u (want 1500, no round end)",
                  (unsigned)recs[0].roundFrames, (unsigned)recs[0].flags);
    UT_ASSERT_MSG(recs[1].roundFrames == 3000u &&
                  !(recs[1].flags & OVERRUN_RECORD_FLAG_ROUND_END),
                  "second record: frames %u flags %u (want 3000, no round end)",
                  (unsigned)recs[1].roundFrames, (unsigned)recs[1].flags);
    UT_ASSERT_MSG(recs[2].roundFrames == 3010u &&
                  (recs[2].flags & OVERRUN_RECORD_FLAG_ROUND_END),
                  "third record: frames %u flags %u (want 3010, round end)",
                  (unsigned)recs[2].roundFrames, (unsigned)recs[2].flags);
    UT_ASSERT_MSG(lastIsOverrun, "the round-end record is not the log's last event");
    /* The frame time the loop recorded, 5.0 ms, in tenths. */
    UT_ASSERT(recs[0].tickLast == 50 && recs[0].budgetMs == 20);
    UT_ASSERT(recs[0].version == OVERRUN_RECORD_VERSION);
    /* A human player and no bots. */
    UT_ASSERT(!(recs[0].flags & OVERRUN_RECORD_FLAG_BOTS) && recs[0].botCount == 0);
    return 0;
}

/* A recorded round with two bots that think, in a game whose computer tank
 * setting is "no", as a server started without -ai has: the 0:30 and 1:00
 * records and the round-end record have the bot pool and a part for each bot
 * with its thinks, and the thinks go up from one record to the next because
 * they count from the round start. The log closes before the bots are removed, as the server's
 * shutdown does it, so the round-end record keeps their parts. */
int run_log_roundtrip_overrun_stats_bots(void) {
    static const BYTE kBots[2] = { 1, 2 };
    ReplayHarness h;
    memset(&h, 0, sizeof(h));
    UT_ASSERT_MSG(replayHarnessStartRecording(&h, "overrunBots", "Tester"),
                  "replayHarnessStartRecording failed");
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    ut_brain_stub_tick_ok(true);
    bool added = true;
    for (int i = 0; i < 2; i++) {
        added = added && serverSimCreateBot(h.sim, kBots[i], "brains/GoalHunter/init.lua",
                                            i == 0 ? "BotA" : "BotB", aiNone, gameOpen,
                                            false, 0, NULL);
    }
    logSetStopHook(serverLifecycleLogRoundEndOverrunStats);
    serverLifecycleResetTickPeak();
    int reports = 0;
    if (added) {
        for (uint32_t frame = 1; frame <= 3010u; frame++) {
            /* The bots' think, then two sim steps, as serverInstanceTick
             * runs a frame. */
            serverSimBotTick(h.sim, aiNone);
            replayHarnessTick(&h, 2);
            serverLifecycleRecordTickMs(5.0);
            if (serverLifecycleCountRoundFrame()) {
                serverLifecycleReportOverrunStats(h.sim);
                reports++;
            }
        }
    }
    /* The server's shutdown order: the log closes, then the bots go. */
    bool stopped = replayHarnessStopRecording(&h);
    serverSimDestroyBots(h.sim);
    logSetStopHook(NULL);
    ut_brain_stub_tick_ok(false);
    ut_brain_stub_lua(false);
    ut_brain_stub_arm(false);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    bool extracted = stopped && extractLogDat(h.path, &buf, &blen);
    size_t  blockStart = 0;
    uint8_t version    = 0;
    bool located = extracted && locateSnapshotMarker(buf, blen, &blockStart, &version);
    OverrunRecord recs[8];
    bool lastIsOverrun = false;
    int n = located ? collectOverruns(buf, blen, blockStart, recs, 8, &lastIsOverrun) : -2;
    free(buf);
    replayHarnessStop(&h);

    UT_ASSERT_MSG(added, "a bot was refused");
    UT_ASSERT_MSG(stopped, "replayHarnessStopRecording failed");
    UT_ASSERT_MSG(located, "the log did not read");
    UT_ASSERT_MSG(reports == 2, "%d reports (want 2)", reports);
    UT_ASSERT_MSG(n == 3, "%d log_OverrunStats records (want 3)", n);
    UT_ASSERT_MSG(lastIsOverrun, "the round-end record is not the log's last event");
    static const uint32_t kFrames[3] = { 1500u, 3000u, 3010u };
    for (int r = 0; r < 3; r++) {
        const OverrunRecord *rec = &recs[r];
        UT_ASSERT_MSG(rec->roundFrames == kFrames[r],
                      "record %d: frames %u", r, (unsigned)rec->roundFrames);
        UT_ASSERT_MSG(((rec->flags & OVERRUN_RECORD_FLAG_ROUND_END) != 0) == (r == 2),
                      "record %d: flags %u", r, (unsigned)rec->flags);
        UT_ASSERT_MSG(rec->flags & OVERRUN_RECORD_FLAG_BOTS,
                      "record %d has no bot pool part", r);
        UT_ASSERT_MSG(rec->activeBots == 2, "record %d: %u active bots (want 2)",
                      r, (unsigned)rec->activeBots);
        UT_ASSERT_MSG(rec->totalThinks > 0, "record %d: the pool has no thinks", r);
        UT_ASSERT_MSG(rec->botCount == 2, "record %d: %u bot parts (want 2)",
                      r, (unsigned)rec->botCount);
        uint32_t sum = 0;
        for (int b = 0; b < 2; b++) {
            UT_ASSERT_MSG(rec->bots[b].player == kBots[b], "record %d bot %d: player %u",
                          r, b, (unsigned)rec->bots[b].player);
            UT_ASSERT_MSG(rec->bots[b].thinks > 0,
                          "record %d: player %u has no thinks", r,
                          (unsigned)rec->bots[b].player);
            sum += rec->bots[b].thinks;
        }
        UT_ASSERT_MSG(sum == rec->totalThinks, "record %d: bot thinks %u, pool %u",
                      r, (unsigned)sum, (unsigned)rec->totalThinks);
    }
    /* Each record is later, so its bots have thought more: the counts are
     * the round's so far, not those of the last 30 seconds. */
    UT_ASSERT(recs[1].bots[0].thinks > recs[0].bots[0].thinks);
    UT_ASSERT(recs[2].bots[0].thinks > recs[1].bots[0].thinks);
    UT_ASSERT(recs[1].totalThinks > recs[0].totalThinks);
    return 0;
}

/* A recorded 4510-frame round has a log_OverrunStats record every 30 seconds
 * of it: at frames 1500, 3000 and 4500, then the round-end record at 4510.
 * The console prints only at 1:00 (frame 3000). */
int run_log_roundtrip_overrun_stats_every_30s(void) {
    uint8_t *buf = NULL;
    size_t   blen = 0;
    int reports = 0;
    uint32_t reportFrame = 0;
    int prints = 0;
    bool extracted = recordOverrunRound("overrunEvery30s", true, 4510u, &buf, &blen,
                                        &reports, &reportFrame, &prints);
    size_t  blockStart = 0;
    uint8_t version    = 0;
    bool located = extracted && locateSnapshotMarker(buf, blen, &blockStart, &version);
    OverrunRecord recs[8];
    bool lastIsOverrun = false;
    int n = located ? collectOverruns(buf, blen, blockStart, recs, 8, &lastIsOverrun) : -2;
    free(buf);

    UT_ASSERT_MSG(extracted, "the round did not record");
    UT_ASSERT_MSG(located, "header parse failed");
    UT_ASSERT_MSG(reports == 3 && reportFrame == 4500u,
                  "%d reports, the last at frame %u (want 3, the last at 4500)",
                  reports, (unsigned)reportFrame);
    UT_ASSERT_MSG(prints == 1, "%d prints (want 1, at 1:00)", prints);
    UT_ASSERT_MSG(n == 4, "%d log_OverrunStats records (want 4)", n);
    static const uint32_t kFrames[4] = { 1500u, 3000u, 4500u, 4510u };
    for (int r = 0; r < 4; r++) {
        UT_ASSERT_MSG(recs[r].roundFrames == kFrames[r],
                      "record %d: frames %u (want %u)", r,
                      (unsigned)recs[r].roundFrames, (unsigned)kFrames[r]);
        UT_ASSERT_MSG(((recs[r].flags & OVERRUN_RECORD_FLAG_ROUND_END) != 0) == (r == 3),
                      "record %d: flags %u", r, (unsigned)recs[r].flags);
    }
    UT_ASSERT_MSG(lastIsOverrun, "the round-end record is not the log's last event");
    return 0;
}

/* When the server writes a player's lag again: when it has none yet, at the
 * round start or a snapshot, a second after the last one, or when the RTT
 * moves by 20 ms or the rewind by 2 entries. */
int run_server_lag_log_due(void) {
    /* No record yet, and an anchor, always write. */
    UT_ASSERT(serverSimLagLogDue(false, 0, 0, 0, 500, 0, 0, false));
    UT_ASSERT(serverSimLagLogDue(true, 500, 80, 4, 510, 80, 4, true));
    /* Nothing changed and under a second: no write. */
    UT_ASSERT(!serverSimLagLogDue(true, 500, 80, 4, 510, 80, 4, false));
    UT_ASSERT(!serverSimLagLogDue(true, 500, 80, 4,
                                  500 + LAG_LOG_INTERVAL_TICKS - 1, 80, 4, false));
    /* A second later. */
    UT_ASSERT(serverSimLagLogDue(true, 500, 80, 4,
                                 500 + LAG_LOG_INTERVAL_TICKS, 80, 4, false));
    /* The tick went back (a new round's count). */
    UT_ASSERT(serverSimLagLogDue(true, 500, 80, 4, 400, 80, 4, false));
    /* The RTT moves: under the step no, at the step yes, both ways. */
    UT_ASSERT(!serverSimLagLogDue(true, 500, 80, 4, 510,
                                  80 + LAG_LOG_RTT_STEP_MS - 1, 4, false));
    UT_ASSERT(serverSimLagLogDue(true, 500, 80, 4, 510,
                                 80 + LAG_LOG_RTT_STEP_MS, 4, false));
    UT_ASSERT(serverSimLagLogDue(true, 500, 80, 4, 510,
                                 80 - LAG_LOG_RTT_STEP_MS, 4, false));
    /* The rewind moves. */
    UT_ASSERT(!serverSimLagLogDue(true, 500, 80, 4, 510, 80,
                                  4 + LAG_LOG_REWIND_STEP - 1, false));
    UT_ASSERT(serverSimLagLogDue(true, 500, 80, 4, 510, 80,
                                 4 + LAG_LOG_REWIND_STEP, false));
    UT_ASSERT(serverSimLagLogDue(true, 500, 80, 4, 510, 80,
                                 4 - LAG_LOG_REWIND_STEP, false));
    return 0;
}

/* A client that flaps its view tick: the rewind computed from it moves by 2
 * entries every log tick (every 2 server ticks). The change-driven records
 * keep at least LAG_LOG_MIN_GAP_TICKS server ticks (5 log ticks) apart, and
 * when the flapping stops the last value still reaches the log. */
int run_server_lag_log_min_gap(void) {
    bool written = false;
    bool pending = false;
    uint32_t lastTick = 0;
    uint16_t lastRtt = 0;
    uint8_t lastRewind = 0;
    uint32_t tick;
    uint32_t prevWrite = 0;
    int writes = 0;
    int closeWrites = 0;

    UT_ASSERT(LAG_LOG_MIN_GAP_TICKS == 10);
    /* The first record is written at once; an anchor too. */
    UT_ASSERT(serverSimLagLogStep(false, 0, 0, 0, &pending, 100, 80, 4, false));
    UT_ASSERT(serverSimLagLogStep(true, 100, 80, 4, &pending, 102, 80, 4, true));
    UT_ASSERT(!pending);

    /* Flap for 60 server ticks: the view tick is 8 or 12 server ticks old,
     * so the rewind is 4 or 6 entries, a full step every log tick. */
    for (tick = 1000; tick < 1060; tick += 2) {
        uint32_t viewAge = ((tick / 2) % 2 == 0) ? 8u : 12u;
        uint8_t rewind = serverSimComputeLagCompTicks(tick, tick - viewAge, 0);
        if (serverSimLagLogStep(written, lastTick, lastRtt, lastRewind,
                                &pending, tick, 0, rewind, false)) {
            if (writes > 0 && tick - prevWrite < LAG_LOG_MIN_GAP_TICKS) {
                closeWrites++;
            }
            writes++;
            prevWrite = tick;
            written = true;
            pending = false;
            lastTick = tick;
            lastRewind = rewind;
        }
    }
    UT_ASSERT_MSG(closeWrites == 0, "%d records closer than the gap", closeWrites);
    /* 60 server ticks with one record at most every 10: at most 6, not 30. */
    UT_ASSERT_MSG(writes >= 2 && writes <= 6, "%d records while flapping (want 2 to 6)",
                  writes);

    /* The flapping stops at a third value, 7 entries (14 server ticks old),
     * which the log does not have yet. It arrives once the gap is over. */
    {
        bool got = false;
        uint8_t finalRewind = serverSimComputeLagCompTicks(1060, 1060 - 14, 0);
        UT_ASSERT(finalRewind == 7);
        for (tick = 1060; tick < 1060 + LAG_LOG_MIN_GAP_TICKS + 2; tick += 2) {
            if (serverSimLagLogStep(written, lastTick, lastRtt, lastRewind,
                                    &pending, tick, 0, finalRewind, false)) {
                UT_ASSERT(tick - lastTick >= LAG_LOG_MIN_GAP_TICKS);
                got = true;
                pending = false;
                lastTick = tick;
                lastRewind = finalRewind;
            }
        }
        UT_ASSERT_MSG(got && lastRewind == 7, "the last value did not reach the log");
    }

    /* A change inside the gap that ends under the step is still written at
     * the gap's end: record at 2000 with rewind 4, a step to 6 at 2002, then
     * 5 (1 from the record) until the gap is over. */
    pending = false;
    UT_ASSERT(!serverSimLagLogStep(true, 2000, 0, 4, &pending, 2002, 0, 6, false));
    UT_ASSERT(pending);
    UT_ASSERT(!serverSimLagLogStep(true, 2000, 0, 4, &pending, 2004, 0, 5, false));
    UT_ASSERT(!serverSimLagLogStep(true, 2000, 0, 4, &pending, 2008, 0, 5, false));
    UT_ASSERT(serverSimLagLogStep(true, 2000, 0, 4, &pending, 2010, 0, 5, false));
    /* With nothing pending, a value under the step is not written. */
    pending = false;
    UT_ASSERT(!serverSimLagLogStep(true, 2000, 0, 4, &pending, 2010, 0, 5, false));
    /* The once-a-second record does not wait for the gap. */
    UT_ASSERT(serverSimLagLogStep(true, 2000, 0, 4, &pending,
                                  2000 + LAG_LOG_INTERVAL_TICKS, 0, 4, false));
    return 0;
}

/* When the server prints its overrun lines during a round: at one minute of
 * game time, then at five, ten, fifteen minutes and so on, and at no other
 * frame. And when it adds the overrun record to the round log: every 30
 * seconds, which includes each frame that prints. A frame is 20 ms, 50 a
 * second. */
int run_server_overrun_stats_due(void) {
    uint32_t frame;
    int prints = 0;

    UT_ASSERT(SERVER_TICK_LENGTH == 20);
    UT_ASSERT(SERVER_OVERRUN_STATS_FIRST_FRAMES == 3000u);
    UT_ASSERT(SERVER_OVERRUN_STATS_INTERVAL_FRAMES == 15000u);
    UT_ASSERT(!serverOverrunStatsDue(0));
    UT_ASSERT(!serverOverrunStatsDue(1));
    UT_ASSERT(!serverOverrunStatsDue(2999));
    UT_ASSERT(serverOverrunStatsDue(3000));     /* 1:00 */
    UT_ASSERT(!serverOverrunStatsDue(3001));
    UT_ASSERT(!serverOverrunStatsDue(6000));    /* 2:00 */
    UT_ASSERT(serverOverrunStatsDue(15000));    /* 5:00 */
    UT_ASSERT(serverOverrunStatsDue(30000));    /* 10:00 */
    UT_ASSERT(serverOverrunStatsDue(45000));    /* 15:00 */
    UT_ASSERT(!serverOverrunStatsDue(45001));

    UT_ASSERT(SERVER_OVERRUN_RECORD_INTERVAL_FRAMES == 1500u);
    UT_ASSERT(!serverOverrunRecordDue(0));
    UT_ASSERT(!serverOverrunRecordDue(1));
    UT_ASSERT(!serverOverrunRecordDue(1499));
    UT_ASSERT(serverOverrunRecordDue(1500));    /* 0:30 */
    UT_ASSERT(!serverOverrunRecordDue(1501));
    UT_ASSERT(serverOverrunRecordDue(3000));    /* 1:00 */
    UT_ASSERT(serverOverrunRecordDue(4500));    /* 1:30 */
    UT_ASSERT(serverOverrunRecordDue(6000));    /* 2:00 */
    UT_ASSERT(serverOverrunRecordDue(15000));   /* 5:00 */
    UT_ASSERT(!serverOverrunRecordDue(15001));

    /* Twenty minutes of frames print five times: 1, 5, 10, 15, 20. They
     * record forty times, once each 30 seconds, and every frame that prints
     * also records. */
    int records = 0;
    bool printWithoutRecord = false;
    for (frame = 1; frame <= 20u * 60u * 50u; frame++) {
        if (serverOverrunStatsDue(frame)) {
            prints++;
            if (!serverOverrunRecordDue(frame)) {
                printWithoutRecord = true;
            }
        }
        if (serverOverrunRecordDue(frame)) {
            records++;
        }
    }
    UT_ASSERT_MSG(prints == 5, "twenty minutes printed %d times (want 5)", prints);
    UT_ASSERT_MSG(records == 40, "twenty minutes recorded %d times (want 40)", records);
    UT_ASSERT_MSG(!printWithoutRecord, "a frame printed with no record");
    return 0;
}

/* A snapshot's player block ends with the tank's four stock values — shells,
 * mines, armour, trees, in that order — for a slot in use, and a slot that is
 * not in use stays the 2-byte stub. Walks the block field by field (the field
 * order the reader consumes) rather than trusting a fixed offset, so a change
 * to the name / location / alliance sections still lands on the stocks.
 *
 * The four values are set to distinct numbers first: they are all 40 at spawn,
 * so a writer that swapped two of them would round-trip by luck otherwise. */
int run_log_roundtrip_snapshot_tank_stocks(void) {
    char fname[64];
    const uint8_t wantShells = 7;
    const uint8_t wantMines  = 11;
    const uint8_t wantArmour = 23;
    const uint8_t wantTrees  = 5;

    mkTempPath(fname, sizeof(fname), "tankstocks");
    remove(fname);

    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");
    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL && gs->tanks[0] != NULL, "no slot-0 tank");
    tankSetShells(gs, &gs->tanks[0], wantShells);
    tankSetMines(gs, &gs->tanks[0], wantMines);
    tankSetArmour(&gs->tanks[0], wantArmour);
    tankSetTrees(gs, &gs->tanks[0], wantTrees);

    /* logStart writes the opening snapshot, which is the one decoded below.
     * Lobby mode would make that an empty world with 16 stubs, and it is
     * process state an earlier test may have left on, so say which one. */
    logCreate();
    logSetLobbyMode(FALSE);
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE), "logStart failed");
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");

    size_t pos = blockStart;
    int code = readByte(buf, blen, pos);
    pos++;
    UT_ASSERT_MSG(code == LOG_EVENT_SNAPSHOT,
                  "expected initial snapshot marker, got %d", code);

    snapshotShape shape;
    UT_ASSERT_MSG(decodeSnapshot(buf, blen, &pos, &shape),
                  "decodeSnapshot failed");
    free(buf);
    remove(fname);

    /* One player joined, so one full block and fifteen not-in-use stubs. */
    UT_ASSERT_MSG(shape.playerFullCount == 1,
                  "full player blocks = %d (want 1)", shape.playerFullCount);
    UT_ASSERT_MSG(shape.playerStubCount == MAX_TANKS - 1,
                  "player stubs = %d (want %d)",
                  shape.playerStubCount, MAX_TANKS - 1);

    /* Walk slot 0: 2 header bytes, 9 fixed fields, name, location, alliances,
     * then the stocks. */
    const uint8_t *b = shape.slot0Block;
    int blockLen = shape.slot0BlockLen;
    UT_ASSERT_MSG(b[0] == 0, "block player number = %d (want 0)", b[0]);
    UT_ASSERT_MSG(b[1] != 0, "slot 0 not marked in use");
    int p = 11;                       /* past the 2 header bytes + 9 fixed */
    UT_ASSERT_MSG(p < blockLen, "block ends before the name");
    p += 1 + b[p];                    /* name */
    UT_ASSERT_MSG(p < blockLen, "block ends before the location");
    p += 1 + b[p];                    /* location */
    UT_ASSERT_MSG(p < blockLen, "block ends before the alliances");
    p += 1 + b[p];                    /* alliance count + entries */

    UT_ASSERT_MSG(p + 4 == blockLen,
                  "%d stock bytes on the end of the block (want 4)",
                  blockLen - p);
    UT_ASSERT_MSG(b[p]     == wantShells, "shells = %d (want %d)", b[p], wantShells);
    UT_ASSERT_MSG(b[p + 1] == wantMines,  "mines = %d (want %d)", b[p+1], wantMines);
    UT_ASSERT_MSG(b[p + 2] == wantArmour, "armour = %d (want %d)", b[p+2], wantArmour);
    UT_ASSERT_MSG(b[p + 3] == wantTrees,  "trees = %d (want %d)", b[p+3], wantTrees);
    return 0;
}

/* log_TankSetStock carries the player and the four values, and only goes out
 * when one of them changed since the last record for that tank: the per-tick
 * pass offers one for every connected tank, so without that rule every tank
 * would write five bytes every tick. */
int run_log_roundtrip_tank_stock_record(void) {
    char fname[64];
    mkTempPath(fname, sizeof(fname), "stockrecord");
    remove(fname);

    /* log_TankSetStock is a world event, so lobby mode would drop it — it is
     * process state an earlier test may have left on, so say which one. */
    logSetLobbyMode(FALSE);
    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    /* Distinct values so a mis-ordered payload cannot match by luck. */
    logAddEvent(log_TankSetStock, 3, 12, 5, 34, 7, NULL);  /* first: written */
    logAddEvent(log_TankSetStock, 3, 12, 5, 34, 7, NULL);  /* same: dropped */
    logAddEvent(log_TankSetStock, 3, 12, 5, 34, 6, NULL);  /* trees moved: written */
    logAddEvent(log_TankSetStock, 4, 12, 5, 34, 6, NULL);  /* other tank: written */
    logWriteTick();

    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");

    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");

    uint8_t got[8];
    int     nGot  = 0;
    int     nSnap = 0;
    eventPayloadCapture stock;
    stock.code = log_TankSetStock;
    stock.len  = -1;
    int rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, &stock);
    free(buf);
    remove(fname);

    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(nGot == 3, "expected 3 events (one dropped), got %d", nGot);
    UT_ASSERT(got[0] == log_TankSetStock);
    UT_ASSERT(got[1] == log_TankSetStock);
    UT_ASSERT(got[2] == log_TankSetStock);
    UT_ASSERT_MSG(stock.len == 5, "payload len = %d (want 5)", stock.len);
    UT_ASSERT_MSG(stock.bytes[0] == 3,  "player = %d", stock.bytes[0]);
    UT_ASSERT_MSG(stock.bytes[1] == 12, "shells = %d", stock.bytes[1]);
    UT_ASSERT_MSG(stock.bytes[2] == 5,  "mines = %d", stock.bytes[2]);
    UT_ASSERT_MSG(stock.bytes[3] == 34, "armour = %d", stock.bytes[3]);
    UT_ASSERT_MSG(stock.bytes[4] == 7,  "trees = %d", stock.bytes[4]);
    return 0;
}

/* -------- log_Pause and log_Resume -------- */

/* One log_Pause or log_Resume record found in a log, and the LOG_EVENT entry
 * it is in, counted from 0. */
typedef struct {
    uint8_t code;
    int     entry;
    int     len;
    uint8_t bytes[16];
} walkedPauseRecord;

/* What collectPauseRecords counts besides the records. writerTicks is the
 * ticks the writer recorded, one per logWriteTick: a LOG_NOEVENTS run of n
 * counts n and a LOG_EVENT block counts 1. It is not the Log Viewer's
 * playback length, which also spends a step on reading each LOG_NOEVENTS
 * record (src/logviewer/screen.c, the comment on writer ticks above
 * LV_WT_STEP_MS). A block that logWriteSnapshot writes around a snapshot is
 * counted as a block too, so two counts compare only when snapshots is the
 * same. */
typedef struct {
    uint32_t writerTicks;
    int      snapshots;
} walkedTicks;

/* Every log_Pause and log_Resume record in a log.dat from pos, in order, with
 * its entry; every other event is stepped over by its framed length, as the
 * viewer does. ticks, when not NULL, receives the counts above. Returns 0 at
 * a clean LOG_QUIT, -1 when the stream does not walk. */
static int collectPauseRecords(const uint8_t *buf, size_t len, size_t pos,
                               walkedPauseRecord *out, int max, int *n,
                               walkedTicks *ticks) {
    int entry = -1;
    walkedTicks counted;
    memset(&counted, 0, sizeof(counted));
    *n = 0;
    while (pos < len) {
        int code = buf[pos++];
        if (code == LOG_QUIT) {
            if (ticks != NULL) *ticks = counted;
            return 0;
        } else if (code == LOG_NOEVENTS) {
            if (pos + 1 > len) return -1;
            counted.writerTicks += buf[pos];
            pos += 1;
        } else if (code == LOG_NOEVENTS_LONG) {
            if (pos + 2 > len) return -1;
            counted.writerTicks += (uint32_t)(buf[pos] | (buf[pos + 1] << 8));
            pos += 2;
        } else if (code == LOG_EVENT_SNAPSHOT) {
            if (!skipSnapshot(buf, len, &pos)) return -1;
            counted.snapshots++;
        } else if (code == LOG_EVENT || code == LOG_EVENT_LONG) {
            int count;
            entry++;
            counted.writerTicks++;
            if (code == LOG_EVENT) {
                if (pos + 1 > len) return -1;
                count = buf[pos];
                pos += 1;
            } else {
                if (pos + 2 > len) return -1;
                count = (buf[pos + 1] << 8) | buf[pos];
                pos += 2;
            }
            for (int i = 0; i < count; i++) {
                if (pos + 3 > len) return -1;
                int ev = buf[pos];
                int plen = (buf[pos + 1] << 8) | buf[pos + 2];
                pos += 3;
                if (pos + (size_t)plen > len) return -1;
                if ((ev == log_Pause || ev == log_Resume) && *n < max) {
                    walkedPauseRecord *w = &out[*n];
                    w->code  = (uint8_t)ev;
                    w->entry = entry;
                    w->len   = plen < (int)sizeof(w->bytes) ? plen : (int)sizeof(w->bytes);
                    memcpy(w->bytes, buf + pos, (size_t)w->len);
                    (*n)++;
                }
                pos += (size_t)plen;
            }
        } else {
            return -1;
        }
    }
    return -1;
}

/* The pause records of the .wbv at path, and its ticks when ticks is not
 * NULL. False when it does not read. */
static bool readPauseRecordsTicks(const char *path, walkedPauseRecord *out,
                                  int max, int *n, walkedTicks *ticks) {
    uint8_t *buf = NULL;
    size_t   blen = 0;
    size_t   start = 0;
    uint8_t  version = 0;
    bool ok = extractLogDat(path, &buf, &blen) &&
              locateSnapshotMarker(buf, blen, &start, &version) &&
              collectPauseRecords(buf, blen, start, out, max, n, ticks) == 0;
    free(buf);
    return ok;
}

/* The pause records of the .wbv at path. False when it does not read. */
static bool readPauseRecords(const char *path, walkedPauseRecord *out, int max,
                             int *n) {
    return readPauseRecordsTicks(path, out, max, n, NULL);
}

/* Whether w is a record of that code with these fields; its decoded record
 * goes to *rec when rec is not NULL. */
static bool pauseRecordIs(const walkedPauseRecord *w, uint8_t code,
                          uint8_t target, uint8_t who, uint8_t reason,
                          PauseRecord *rec) {
    PauseRecord r;
    bool decoded = w->code == code &&
                   (code == log_Pause ? pauseRecordDecodePause(w->bytes, w->len, &r)
                                      : pauseRecordDecodeResume(w->bytes, w->len, &r));
    if (!decoded) return false;
    if (rec != NULL) *rec = r;
    return r.target == target && r.who == who && r.reason == reason;
}

/* n frames the way the server loop runs them: a paused game runs no tick. */
static void pauseFrames(ServerSim *sim, uint32_t *frame, int n) {
    for (int i = 0; i < n; i++) {
        serverSimLocalTick(sim, (*frame)++, NULL, NULL);
    }
}

/* Both payloads come back with the values written, every byte of the length
 * where the layout puts it. A payload one byte short is refused; one byte
 * longer reads the same values. */
int run_pause_record_codec(void) {
    PauseRecord in, back;
    uint8_t     buf[RESUME_RECORD_BYTES + 1];

    memset(&in, 0, sizeof(in));
    in.target   = PAUSE_RECORD_TARGET_GAME;
    in.who      = 7;
    in.reason   = SIM_PAUSE_REASON_NO_HUMANS;
    in.lengthMs = 0x12345678u;

    /* log_Pause */
    UT_ASSERT(pauseRecordEncodePause(&in, buf, PAUSE_RECORD_BYTES - 1) == 0);
    UT_ASSERT(pauseRecordEncodePause(&in, buf, (int)sizeof(buf)) == PAUSE_RECORD_BYTES);
    UT_ASSERT(buf[0] == 1 && buf[1] == 7 && buf[2] == SIM_PAUSE_REASON_NO_HUMANS);
    UT_ASSERT(pauseRecordDecodePause(buf, PAUSE_RECORD_BYTES, &back));
    UT_ASSERT(back.target == in.target && back.who == in.who &&
              back.reason == in.reason && back.lengthMs == 0);
    UT_ASSERT_MSG(!pauseRecordDecodePause(buf, PAUSE_RECORD_BYTES - 1, &back),
                  "a log_Pause one byte short must be refused");
    buf[PAUSE_RECORD_BYTES] = 0xEE;
    UT_ASSERT(pauseRecordDecodePause(buf, PAUSE_RECORD_BYTES + 1, &back));
    UT_ASSERT(back.target == in.target && back.who == in.who &&
              back.reason == in.reason);

    /* log_Resume */
    in.target = PAUSE_RECORD_TARGET_BOTS;
    in.who    = SIM_PAUSE_WHO_CONSOLE;
    in.reason = SIM_PAUSE_REASON_MANUAL;
    UT_ASSERT(pauseRecordEncodeResume(&in, buf, RESUME_RECORD_BYTES - 1) == 0);
    UT_ASSERT(pauseRecordEncodeResume(&in, buf, (int)sizeof(buf)) == RESUME_RECORD_BYTES);
    UT_ASSERT(buf[0] == 0 && buf[1] == SIM_PAUSE_WHO_CONSOLE &&
              buf[2] == SIM_PAUSE_REASON_MANUAL);
    UT_ASSERT_MSG(buf[3] == 0x12 && buf[4] == 0x34 && buf[5] == 0x56 && buf[6] == 0x78,
                  "length bytes %02X %02X %02X %02X", buf[3], buf[4], buf[5], buf[6]);
    UT_ASSERT(pauseRecordDecodeResume(buf, RESUME_RECORD_BYTES, &back));
    UT_ASSERT(memcmp(&back, &in, sizeof(in)) == 0);
    UT_ASSERT_MSG(!pauseRecordDecodeResume(buf, RESUME_RECORD_BYTES - 1, &back),
                  "a log_Resume one byte short must be refused");
    buf[RESUME_RECORD_BYTES] = 0xEE;
    UT_ASSERT(pauseRecordDecodeResume(buf, RESUME_RECORD_BYTES + 1, &back));
    UT_ASSERT(memcmp(&back, &in, sizeof(in)) == 0);

    /* The length holds to a u32. */
    UT_ASSERT(pauseRecordLengthMs(5u) == 5u);
    UT_ASSERT(pauseRecordLengthMs(0x100000000ull) == 0xFFFFFFFFu);
    return 0;
}

/* A recorded game: a bot pause from slot 0 and its end from the console,
 * then a game pause from the console and its end from slot 0 after at least
 * 30 ms. The four records come back in order with their fields. The bot
 * pause's two are in different entries, since the game ran between them; the
 * game pause's two are in one entry, since a paused game writes none. */
int run_log_roundtrip_pause_records(void) {
    ReplayHarness     h;
    ReplayHarness     c;
    walkedPauseRecord recs[8];
    walkedPauseRecord none[2];
    walkedTicks       ticks;
    walkedTicks       controlTicks;
    PauseRecord       gameResume;
    uint32_t          frame = 0;
    int               n = 0;
    int               controlN = 0;
    bool              recorded;
    bool              controlRecorded;
    bool              read = false;
    bool              controlRead = false;

    memset(&h, 0, sizeof(h));
    memset(&c, 0, sizeof(c));
    memset(&gameResume, 0, sizeof(gameResume));
    memset(&ticks, 0, sizeof(ticks));
    memset(&controlTicks, 0, sizeof(controlTicks));
    logSetStopHook(NULL);

    /* The control: the same frames with no pause, for the writer ticks. */
    bolo_srand(0x9A05E7u);
    controlRecorded = replayHarnessStartRecording(&c, "pauseRecordsControl", "Tester");
    if (controlRecorded) {
        pauseFrames(c.sim, &frame, 5 + 10 + 5 + 10);
        controlRecorded = replayHarnessStopRecording(&c);
    }
    if (controlRecorded) {
        controlRead = readPauseRecordsTicks(c.path, none, 2, &controlN, &controlTicks);
    }
    replayHarnessStop(&c);
    frame = 0;

    bolo_srand(0x9A05E7u);
    recorded = replayHarnessStartRecording(&h, "pauseRecords", "Tester");
    if (recorded) {
        pauseFrames(h.sim, &frame, 5);
        serverSimSetManualPause(h.sim, SIM_PAUSE_BOTS, true, 0);
        pauseFrames(h.sim, &frame, 10);
        serverSimSetManualPause(h.sim, SIM_PAUSE_BOTS, false, SIM_PAUSE_WHO_CONSOLE);
        pauseFrames(h.sim, &frame, 5);
        serverSimSetManualPause(h.sim, SIM_PAUSE_GAME, true, SIM_PAUSE_WHO_CONSOLE);
        pauseFrames(h.sim, &frame, 5);
        SDL_Delay(40);
        serverSimSetManualPause(h.sim, SIM_PAUSE_GAME, false, 0);
        pauseFrames(h.sim, &frame, 10);
        recorded = replayHarnessStopRecording(&h);
    }
    if (recorded) {
        read = readPauseRecordsTicks(h.path, recs, 8, &n, &ticks);
    }
    replayHarnessStop(&h);

    UT_ASSERT_MSG(controlRecorded && controlRead, "the control game could not be recorded");
    UT_ASSERT_MSG(controlN == 0, "the control game has %d pause records", controlN);
    UT_ASSERT_MSG(recorded, "the game could not be recorded");
    UT_ASSERT_MSG(read, "the recording does not walk");
    /* The paused frames wrote nothing, and the records went into entries
     * the game wrote anyway: the same writer ticks as the control. */
    UT_ASSERT_MSG(ticks.snapshots == controlTicks.snapshots,
                  "%d snapshots against %d in the control", ticks.snapshots,
                  controlTicks.snapshots);
    UT_ASSERT_MSG(ticks.writerTicks == controlTicks.writerTicks,
                  "%u writer ticks against %u in the control: a pause added an entry",
                  (unsigned)ticks.writerTicks, (unsigned)controlTicks.writerTicks);
    UT_ASSERT_MSG(n == 4, "%d pause records (want 4)", n);
    UT_ASSERT_MSG(pauseRecordIs(&recs[0], log_Pause, PAUSE_RECORD_TARGET_BOTS, 0,
                                SIM_PAUSE_REASON_MANUAL, NULL),
                  "first: not log_Pause of the AI players from slot 0");
    UT_ASSERT_MSG(pauseRecordIs(&recs[1], log_Resume, PAUSE_RECORD_TARGET_BOTS,
                                SIM_PAUSE_WHO_CONSOLE, SIM_PAUSE_REASON_MANUAL, NULL),
                  "second: not log_Resume of the AI players from the console");
    UT_ASSERT_MSG(pauseRecordIs(&recs[2], log_Pause, PAUSE_RECORD_TARGET_GAME,
                                SIM_PAUSE_WHO_CONSOLE, SIM_PAUSE_REASON_MANUAL, NULL),
                  "third: not log_Pause of the game from the console");
    UT_ASSERT_MSG(pauseRecordIs(&recs[3], log_Resume, PAUSE_RECORD_TARGET_GAME, 0,
                                SIM_PAUSE_REASON_MANUAL, &gameResume),
                  "fourth: not log_Resume of the game from slot 0");
    UT_ASSERT_MSG(gameResume.lengthMs >= 30u && gameResume.lengthMs < 60000u,
                  "the game pause lasted %u ms (want 30 to 59999)",
                  (unsigned)gameResume.lengthMs);
    UT_ASSERT_MSG(recs[0].entry != recs[1].entry,
                  "the bot pause's two records are in one entry (%d)", recs[0].entry);
    UT_ASSERT_MSG(recs[2].entry == recs[3].entry,
                  "the game pause's records are in entries %d and %d",
                  recs[2].entry, recs[3].entry);
    return 0;
}

/* A recording closed while the game is paused holds the log_Pause: no frame
 * wrote it, so the close does. */
int run_log_pause_record_at_close(void) {
    ReplayHarness     h;
    walkedPauseRecord recs[4];
    uint32_t          frame = 0;
    int               n = 0;
    bool              recorded;
    bool              read = false;

    memset(&h, 0, sizeof(h));
    logSetStopHook(NULL);
    recorded = replayHarnessStartRecording(&h, "pauseAtClose", "Tester");
    if (recorded) {
        pauseFrames(h.sim, &frame, 5);
        serverSimSetManualPause(h.sim, SIM_PAUSE_GAME, true, SIM_PAUSE_WHO_CONSOLE);
        pauseFrames(h.sim, &frame, 5);
        recorded = replayHarnessStopRecording(&h);
    }
    if (recorded) {
        read = readPauseRecords(h.path, recs, 4, &n);
    }
    replayHarnessStop(&h);

    UT_ASSERT_MSG(recorded, "the game could not be recorded");
    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == 1, "%d pause records (want 1)", n);
    UT_ASSERT_MSG(pauseRecordIs(&recs[0], log_Pause, PAUSE_RECORD_TARGET_GAME,
                                SIM_PAUSE_WHO_CONSOLE, SIM_PAUSE_REASON_MANUAL, NULL),
                  "the record is not log_Pause of the game from the console");
    return 0;
}

/* -pausewhenempty: a game with no player waits, which writes log_Pause with
 * nobody as who and no human players as the reason; a human joining ends the
 * wait, which writes the log_Resume with the same two. Both are in the first
 * entry after the wait. */
int run_log_pause_records_no_humans(void) {
    char              fname[64];
    BYTE              emap[6000] = E_MAP;
    walkedPauseRecord recs[4];
    uint32_t          frame = 0;
    int               n = 0;
    bool              waited;
    bool              started;
    bool              read;

    mkTempPath(fname, sizeof(fname), "pausenohumans");
    remove(fname);
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                               gameOpen, false, 0, -1);
    UT_ASSERT_MSG(sim != NULL, "serverSimCreateCompressed failed");
    serverSimSetLobbyEnabled(sim, false);
    serverSimStartGame(sim);

    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    logCreate();
    if (!logStart(fname, sim, 0, MAX_TANKS, FALSE)) {
        logDestroy();
        serverSimDestroy(sim);
        UT_FAIL("logStart failed");
    }
    logWriteTick();

    serverSimSetPauseWhenEmpty(sim, true);
    pauseFrames(sim, &frame, 5);
    waited = serverSimIsPausedForEmpty(sim);
    serverSimAddPlayer(sim, 1, "Human", false);
    pauseFrames(sim, &frame, 5);
    started = !serverSimIsGamePaused(sim);

    logStop();
    logDestroy();
    serverSimDestroy(sim);
    read = readPauseRecords(fname, recs, 4, &n);
    remove(fname);

    UT_ASSERT_MSG(waited, "the game did not wait for a human player");
    UT_ASSERT_MSG(started, "the human player joining did not start the game");
    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == 2, "%d pause records (want 2)", n);
    UT_ASSERT_MSG(pauseRecordIs(&recs[0], log_Pause, PAUSE_RECORD_TARGET_GAME,
                                SIM_PAUSE_WHO_NONE, SIM_PAUSE_REASON_NO_HUMANS, NULL),
                  "first: not log_Pause of the game for no human players");
    UT_ASSERT_MSG(pauseRecordIs(&recs[1], log_Resume, PAUSE_RECORD_TARGET_GAME,
                                SIM_PAUSE_WHO_NONE, SIM_PAUSE_REASON_NO_HUMANS, NULL),
                  "second: not log_Resume of the game for no human players");
    UT_ASSERT_MSG(recs[0].entry == recs[1].entry,
                  "the wait's records are in entries %d and %d",
                  recs[0].entry, recs[1].entry);
    return 0;
}

/* A player's own pause, five times in one recorded game: resumed by the
 * pauser, resumed by another player after 30 seconds, ended by the time
 * limit, resumed from the console, and ended by the pauser leaving. Each
 * writes a log_Pause naming the pauser with the player reason and, when
 * its countdown is over, a log_Resume naming who resumed it (a slot, the
 * console, or nobody) with the reason it ended. The cooldown after each is
 * cut short by hand: it is not what is tested here. */
static void playerPauseCycleEnd(ServerSim *sim, uint32_t *frame) {
    pauseFrames(sim, frame,
                (int)(SIM_TIMEOUT_COUNTDOWN_SECONDS * 50) + 1);
    sim->pause.timeout.cooldownFrames = 0;
    pauseFrames(sim, frame, 2);
}

int run_player_pause_records(void) {
    char              fname[64];
    walkedPauseRecord recs[16];
    BoloAddr          addr;
    uint32_t          frame = 0;
    int               n = 0;
    bool              steps = true;
    bool              read;

    mkTempPath(fname, sizeof(fname), "playerpauserecords");
    remove(fname);
    ServerSim *sim = ut_make_running_sim("Alice");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");
    serverSimAddPlayer(sim, 1, "Bob", false);
    UT_ASSERT(boloAddrParse("10.0.0.1", 27500, &addr));
    serverSimSetRejoinAddress(sim, 0, &addr);
    UT_ASSERT(boloAddrParse("10.0.0.2", 27500, &addr));
    serverSimSetRejoinAddress(sim, 1, &addr);
    serverSimSetPausesPerPlayer(sim, 3);

    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    logCreate();
    if (!logStart(fname, sim, 0, MAX_TANKS, FALSE)) {
        logDestroy();
        serverSimDestroy(sim);
        UT_FAIL("logStart failed");
    }
    logWriteTick();
    pauseFrames(sim, &frame, 5);

    /* 1. Alice pauses and resumes. */
    steps = steps && serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK;
    pauseFrames(sim, &frame, 50);
    steps = steps && serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK;
    playerPauseCycleEnd(sim, &frame);
    /* 2. Bob pauses; Alice resumes after 30 seconds. */
    steps = steps && serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_OK;
    pauseFrames(sim, &frame, SIM_TIMEOUT_OTHERS_RESUME_SECONDS * 50);
    steps = steps && serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK;
    playerPauseCycleEnd(sim, &frame);
    /* 3. Alice pauses and nobody resumes: the time limit. */
    steps = steps && serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK;
    pauseFrames(sim, &frame, SIM_TIMEOUT_MAX_SECONDS * 50);
    steps = steps && serverSimGetPlayerTimeoutCountdown(sim) > 0;
    playerPauseCycleEnd(sim, &frame);
    /* 4. Bob pauses; the console resumes. */
    steps = steps && serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_OK;
    pauseFrames(sim, &frame, 50);
    steps = steps && serverSimConsoleEndPlayerPause(sim);
    playerPauseCycleEnd(sim, &frame);
    /* 5. Alice pauses and leaves. */
    steps = steps && serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK;
    pauseFrames(sim, &frame, 50);
    serverSimRemovePlayer(sim, 0);
    playerPauseCycleEnd(sim, &frame);
    steps = steps && !serverSimIsGamePaused(sim);

    logStop();
    logDestroy();
    serverSimDestroy(sim);
    read = readPauseRecords(fname, recs, 16, &n);
    remove(fname);

    UT_ASSERT_MSG(steps, "a pause or a resume was refused, or the game "
                         "stayed paused");
    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == 10, "%d pause records (want 10)", n);
    static const struct {
        uint8_t     who;
        uint8_t     reason;
        const char *what;
    } kResumes[5] = {
        { 0,                     SIM_PAUSE_REASON_PLAYER,      "resumed by the pauser" },
        { 0,                     SIM_PAUSE_REASON_PLAYER,      "resumed by another player" },
        { SIM_PAUSE_WHO_NONE,    SIM_PAUSE_REASON_TIME_LIMIT,  "the time limit" },
        { SIM_PAUSE_WHO_CONSOLE, SIM_PAUSE_REASON_PLAYER,      "resumed from the console" },
        { SIM_PAUSE_WHO_NONE,    SIM_PAUSE_REASON_PAUSER_LEFT, "the pauser left" },
    };
    static const uint8_t kPausers[5] = { 0, 1, 0, 1, 0 };
    for (int i = 0; i < 5; i++) {
        UT_ASSERT_MSG(pauseRecordIs(&recs[2 * i], log_Pause,
                                    PAUSE_RECORD_TARGET_GAME, kPausers[i],
                                    SIM_PAUSE_REASON_PLAYER, NULL),
                      "%s: the log_Pause does not name slot %u with the "
                      "player reason", kResumes[i].what,
                      (unsigned)kPausers[i]);
        UT_ASSERT_MSG(pauseRecordIs(&recs[2 * i + 1], log_Resume,
                                    PAUSE_RECORD_TARGET_GAME, kResumes[i].who,
                                    kResumes[i].reason, NULL),
                      "%s: the log_Resume does not name who %u with reason %u",
                      kResumes[i].what, (unsigned)kResumes[i].who,
                      (unsigned)kResumes[i].reason);
    }
    return 0;
}

/* The single player freeze (serverSimNoteSoloFreeze): one log_Pause when it
 * begins and one log_Resume, with at least 30 ms, when it ends, for the game
 * with nobody as who and the single player reason. A second "on" or "off" in
 * a row adds nothing. */
int run_log_solo_freeze_records(void) {
    char              fname[64];
    walkedPauseRecord recs[4];
    PauseRecord       resume;
    uint32_t          frame = 0;
    int               n = 0;
    bool              read;

    mkTempPath(fname, sizeof(fname), "solofreeze");
    remove(fname);
    logSetStopHook(NULL);
    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    threadsWaitForMutex();
    serverSimNoteSoloFreeze(sim, true);
    serverSimNoteSoloFreeze(sim, true);
    threadsReleaseMutex();
    SDL_Delay(40);
    threadsWaitForMutex();
    serverSimNoteSoloFreeze(sim, false);
    serverSimNoteSoloFreeze(sim, false);
    threadsReleaseMutex();
    pauseFrames(sim, &frame, 5);

    logStop();
    logDestroy();
    serverSimDestroy(sim);
    memset(&resume, 0, sizeof(resume));
    read = readPauseRecords(fname, recs, 4, &n);
    remove(fname);

    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == 2, "%d pause records (want 2)", n);
    UT_ASSERT_MSG(pauseRecordIs(&recs[0], log_Pause, PAUSE_RECORD_TARGET_GAME,
                                SIM_PAUSE_WHO_NONE, SIM_PAUSE_REASON_SINGLE_PLAYER, NULL),
                  "first: not log_Pause of a single player game");
    UT_ASSERT_MSG(pauseRecordIs(&recs[1], log_Resume, PAUSE_RECORD_TARGET_GAME,
                                SIM_PAUSE_WHO_NONE, SIM_PAUSE_REASON_SINGLE_PLAYER,
                                &resume),
                  "second: not log_Resume of a single player game");
    UT_ASSERT_MSG(resume.lengthMs >= 30u && resume.lengthMs < 60000u,
                  "the freeze lasted %u ms (want 30 to 59999)",
                  (unsigned)resume.lengthMs);
    return 0;
}

/* A recording closed during the single player freeze holds its log_Pause. */
int run_log_solo_freeze_record_at_close(void) {
    char              fname[64];
    walkedPauseRecord recs[4];
    int               n = 0;
    bool              read;

    mkTempPath(fname, sizeof(fname), "solofreezeclose");
    remove(fname);
    logSetStopHook(NULL);
    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    threadsWaitForMutex();
    serverSimNoteSoloFreeze(sim, true);
    threadsReleaseMutex();
    logStop();
    logDestroy();
    serverSimDestroy(sim);
    read = readPauseRecords(fname, recs, 4, &n);
    remove(fname);

    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == 1, "%d pause records (want 1)", n);
    UT_ASSERT_MSG(pauseRecordIs(&recs[0], log_Pause, PAUSE_RECORD_TARGET_GAME,
                                SIM_PAUSE_WHO_NONE, SIM_PAUSE_REASON_SINGLE_PLAYER, NULL),
                  "the record is not log_Pause of a single player game");
    return 0;
}

/* logStop writes an event added after the last logWriteTick, as one last
 * entry. A recording with nothing waiting and no stop hook ends as it always
 * has: its last tick's entry, then LOG_QUIT. The two are made the same way
 * from the same sim, so they are the same bytes up to the control's LOG_QUIT,
 * and the other has the one entry more. */
int run_log_stop_keeps_pending_events(void) {
    char     control[64];
    char     pending[64];
    uint8_t *a = NULL;
    uint8_t *b = NULL;
    size_t   alen = 0;
    size_t   blen = 0;
    bool     okA, okB;

    mkTempPath(control, sizeof(control), "pendingcontrol");
    mkTempPath(pending, sizeof(pending), "pending");
    remove(control);
    remove(pending);
    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");
    logCreate();

    okA = logStart(control, sim, 0, MAX_TANKS, FALSE);
    if (okA) {
        logWriteTick();
        logAddEvent(log_LobbyEnter, 0, 0, 0, 0, 0, NULL);
        logWriteTick();
        logStop();
    }
    okB = logStart(pending, sim, 0, MAX_TANKS, FALSE);
    if (okB) {
        logWriteTick();
        logAddEvent(log_LobbyEnter, 0, 0, 0, 0, 0, NULL);
        logWriteTick();
        logAddEvent(log_CountdownStart, 0, 0, 0, 0, 0, NULL);
        logStop();
    }
    logDestroy();
    serverSimDestroy(sim);
    okA = okA && extractLogDat(control, &a, &alen);
    okB = okB && extractLogDat(pending, &b, &blen);
    remove(control);
    remove(pending);

    bool controlEnds = okA && alen >= 7 &&
                       a[alen - 7] == LOG_EVENT && a[alen - 6] == 1 &&
                       a[alen - 5] == log_LobbyEnter && a[alen - 4] == 0 &&
                       a[alen - 3] == 0 &&
                       a[alen - 2] == LOG_QUIT && a[alen - 1] == LOG_QUIT;
    bool samePrefix = okA && okB && blen == alen + 5 &&
                      memcmp(a, b, alen - 2) == 0;
    bool lastEntry = samePrefix &&
                     b[alen - 2] == LOG_EVENT && b[alen - 1] == 1 &&
                     b[alen] == log_CountdownStart && b[alen + 1] == 0 &&
                     b[alen + 2] == 0 &&
                     b[alen + 3] == LOG_QUIT && b[alen + 4] == LOG_QUIT;
    free(a);
    free(b);

    UT_ASSERT_MSG(okA && okB, "a recording could not be made or read");
    UT_ASSERT_MSG(controlEnds,
                  "the recording with nothing waiting does not end with its last "
                  "tick's entry and LOG_QUIT");
    UT_ASSERT_MSG(samePrefix,
                  "the recording with an event waiting is not the control's bytes "
                  "and one entry (%u and %u bytes)", (unsigned)alen, (unsigned)blen);
    UT_ASSERT_MSG(lastEntry,
                  "the event waiting at the close is not the last entry before LOG_QUIT");
    return 0;
}

/* The other thread: a caller that holds the threads mutex and is not the
 * thread that pinned the log, as the server console is. */
static int SDLCALL pauseFromOtherThread(void *data) {
    ServerSim *sim = (ServerSim *)data;
    threadsWaitForMutex();
    /* Not the owner: logAddEvent drops this. */
    logAddEvent(log_CountdownStart, 0, 0, 0, 0, 0, NULL);
    serverSimSetManualPause(sim, SIM_PAUSE_BOTS, true, SIM_PAUSE_WHO_CONSOLE);
    threadsReleaseMutex();
    return 0;
}

/* A pause set from a thread other than the log's owner, holding the threads
 * mutex, is in the recording (logAddEventHoldingThreadsMutex), while
 * logAddEvent from that thread still drops its event. */
int run_log_pause_record_other_thread(void) {
    char              fname[64];
    walkedPauseRecord recs[4];
    uint8_t           got[16];
    int               nGot = 0;
    int               nSnap = 0;
    int               n = 0;
    int               rc;
    uint8_t          *buf = NULL;
    size_t            blen = 0;
    size_t            blockStart = 0;
    uint8_t           version = 0;

    mkTempPath(fname, sizeof(fname), "pauseotherthread");
    remove(fname);
    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    ServerSim *sim = startTestLog(fname);   /* pins the log to this thread */
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    SDL_Thread *t = SDL_CreateThread(pauseFromOtherThread, "pause-console", sim);
    if (t != NULL) {
        SDL_WaitThread(t, NULL);
    }
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    bool extracted = extractLogDat(fname, &buf, &blen);
    bool located = extracted && locateSnapshotMarker(buf, blen, &blockStart, &version);
    rc = located ? walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                           &nSnap, NULL)
                 : -100;
    free(buf);
    bool read = readPauseRecords(fname, recs, 4, &n);
    remove(fname);

    UT_ASSERT_MSG(t != NULL, "SDL_CreateThread returned NULL");
    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(nGot == 1 && got[0] == log_Pause,
                  "%d events, the first %u (want the log_Pause alone)", nGot,
                  nGot > 0 ? (unsigned)got[0] : 0u);
    UT_ASSERT_MSG(read && n == 1, "%d pause records (want 1)", n);
    UT_ASSERT_MSG(pauseRecordIs(&recs[0], log_Pause, PAUSE_RECORD_TARGET_BOTS,
                                SIM_PAUSE_WHO_CONSOLE, SIM_PAUSE_REASON_MANUAL, NULL),
                  "the record is not log_Pause of the AI players from the console");
    return 0;
}

/* Record a game, with or without a 5 s game pause in the middle, play it
 * back to the world it recorded, and give its playback length and its
 * writer ticks. */
static bool recordPausedGame(const char *tag, bool withPause, ReplayHarness *h,
                             ReplayFileInfo *info, walkedTicks *ticks,
                             char *why, size_t whyLen) {
    walkedPauseRecord recs[4];
    int n = 0;
    uint32_t frame = 0;

    memset(h, 0, sizeof(*h));
    if (!replayHarnessStartRecording(h, tag, "Tester")) {
        snprintf(why, whyLen, "could not start the recording");
        return false;
    }
    pauseFrames(h->sim, &frame, 20);
    if (withPause) {
        serverSimSetManualPause(h->sim, SIM_PAUSE_GAME, true,
                                SIM_PAUSE_WHO_CONSOLE);
        pauseFrames(h->sim, &frame, 5 * 50);   /* 5 s of 20 ms frames */
        serverSimSetManualPause(h->sim, SIM_PAUSE_GAME, false,
                                SIM_PAUSE_WHO_CONSOLE);
    }
    pauseFrames(h->sim, &frame, 20);
    if (!replayHarnessStopRecording(h) || !replayHarnessDecode(h)) {
        snprintf(why, whyLen, "could not stop or decode %s", h->path);
        return false;
    }
    if (!replayHarnessCompare(h)) {
        snprintf(why, whyLen, "%s", replayHarnessDiff(h));
        return false;
    }
    ReplayWorld *w = (ReplayWorld *)malloc(sizeof(*w));
    bool decoded = w != NULL && replayHarnessDecodeFile(h->path, w, info);
    free(w);
    if (!decoded) {
        snprintf(why, whyLen, "could not decode %s for its length", h->path);
        return false;
    }
    if (!readPauseRecordsTicks(h->path, recs, 4, &n, ticks)) {
        snprintf(why, whyLen, "could not walk %s for its ticks", h->path);
        return false;
    }
    return true;
}

/* A game recorded with a 5 s game pause, and the same game with none. Each
 * plays back to the world it recorded. The paused frames wrote nothing: both
 * recordings hold the same writer ticks, and the pause's two records are in
 * an entry the game wrote anyway, the first after the resume.
 *
 * The playback length is not the same, and by exactly one step. The Log
 * Viewer spends a 20 ms step reading each LOG_NOEVENTS record on top of the
 * n steps it stands for (src/logviewer/screen.c, the comment on writer ticks
 * above LV_WT_STEP_MS: "a LOG_NOEVENTS run ... cost[s] playback 20 ms more
 * than the writer ticks behind them"). In a game where nothing moves the
 * entry with the two records splits one quiet run in two, as any event
 * written in a quiet stretch does, so the paused game plays one step longer.
 * More than one step would be an entry the pause added. */
int run_sim_pause_recording_round_trip(void) {
    ReplayHarness  a, b;
    ReplayFileInfo ia, ib;
    walkedTicks    ta, tb;
    char why[256] = "";

    memset(&ia, 0, sizeof(ia));
    memset(&ib, 0, sizeof(ib));
    memset(&ta, 0, sizeof(ta));
    memset(&tb, 0, sizeof(tb));
    logSetStopHook(NULL);
    bool okA = recordPausedGame("pauseGame", true, &a, &ia, &ta, why, sizeof(why));
    replayHarnessStop(&a);
    UT_ASSERT_MSG(okA, "the paused game: %s", why);
    bool okB = recordPausedGame("noPause", false, &b, &ib, &tb, why, sizeof(why));
    replayHarnessStop(&b);
    UT_ASSERT_MSG(okB, "the plain game: %s", why);
    UT_ASSERT_MSG(ta.snapshots == tb.snapshots, "%d snapshots against %d",
                  ta.snapshots, tb.snapshots);
    UT_ASSERT_MSG(ta.writerTicks == tb.writerTicks,
                  "the pause must add no entry to the recording "
                  "(%u writer ticks against %u)",
                  (unsigned)ta.writerTicks, (unsigned)tb.writerTicks);
    UT_ASSERT_MSG(ia.ticks == ib.ticks + 1 && ia.totalTimeMs == ib.totalTimeMs + 20u,
                  "the paused game must play one step longer, for the quiet run "
                  "its records split (%d ticks %u ms against %d ticks %u ms)",
                  ia.ticks, (unsigned)ia.totalTimeMs,
                  ib.ticks, (unsigned)ib.totalTimeMs);
    return 0;
}

/* -------- Records of a long pause, past the 64 KB buffer -------- */

/* The longest chat text, 255 bytes, with the record's place in the test in
 * its first two bytes so the order can be read back. 260 bytes a record. */
static void addBacklogChat(uint16_t id) {
    char pstr[256];
    pstr[0] = (char)255;
    memset(pstr + 1, 'x', 255);
    pstr[1] = (char)(id >> 8);
    pstr[2] = (char)(id & 0xFF);
    logAddEvent(log_MessageAll, 1, 0, 0, 0, 0, pstr);
}

/* A log_Pause, or a log_Resume, of the game from the console. */
static void addBacklogPauseRecord(bool resume) {
    PauseRecord r;
    uint8_t     b[RESUME_RECORD_BYTES];
    int         n;
    memset(&r, 0, sizeof(r));
    r.target   = PAUSE_RECORD_TARGET_GAME;
    r.who      = SIM_PAUSE_WHO_CONSOLE;
    r.reason   = SIM_PAUSE_REASON_MANUAL;
    r.lengthMs = resume ? 1234u : 0u;
    n = resume ? pauseRecordEncodeResume(&r, b, (int)sizeof(b))
               : pauseRecordEncodePause(&r, b, (int)sizeof(b));
    logAddEvent(resume ? log_Resume : log_Pause, 0, 0, 0, 0,
                (unsigned short)n, (char *)b);
}

/* One record read back: its code and, for a chat record, the place in its
 * first two text bytes. */
typedef struct {
    uint8_t  code;
    uint16_t id;
} backlogRecord;

/* Every record of a log.dat from pos, in order, and the count of event
 * entries. A log_PlayerAccount is stepped over: the log writes one for the
 * seated player itself. Returns 0 at a clean LOG_QUIT, -1 when the stream does
 * not walk or holds more than max records. */
static int collectBacklogRecords(const uint8_t *buf, size_t len, size_t pos,
                                 backlogRecord *out, int max, int *n,
                                 int *entries) {
    *n = 0;
    *entries = 0;
    while (pos < len) {
        int code = buf[pos++];
        if (code == LOG_QUIT) {
            return 0;
        } else if (code == LOG_NOEVENTS) {
            pos += 1;
        } else if (code == LOG_NOEVENTS_LONG) {
            pos += 2;
        } else if (code == LOG_EVENT_SNAPSHOT) {
            if (!skipSnapshot(buf, len, &pos)) return -1;
        } else if (code == LOG_EVENT || code == LOG_EVENT_LONG) {
            int count;
            (*entries)++;
            if (code == LOG_EVENT) {
                if (pos + 1 > len) return -1;
                count = buf[pos];
                pos += 1;
            } else {
                if (pos + 2 > len) return -1;
                count = (buf[pos + 1] << 8) | buf[pos];
                pos += 2;
            }
            for (int i = 0; i < count; i++) {
                if (pos + 3 > len) return -1;
                int ev = buf[pos];
                int plen = (buf[pos + 1] << 8) | buf[pos + 2];
                pos += 3;
                if (pos + (size_t)plen > len) return -1;
                if (ev == log_PlayerAccount) {
                    pos += (size_t)plen;
                    continue;
                }
                if (*n >= max) return -1;
                out[*n].code = (uint8_t)ev;
                out[*n].id = 0;
                if (ev == log_MessageAll && plen >= 4) {
                    out[*n].id = (uint16_t)((buf[pos + 2] << 8) | buf[pos + 3]);
                }
                (*n)++;
                pos += (size_t)plen;
            }
        } else {
            return -1;
        }
    }
    return -1;
}

/* The records and event entries of the .wbv at path. False when it does not
 * read. */
static bool readBacklogRecords(const char *path, backlogRecord *out, int max,
                               int *n, int *entries) {
    uint8_t *buf = NULL;
    size_t   blen = 0;
    size_t   start = 0;
    uint8_t  version = 0;
    bool ok = extractLogDat(path, &buf, &blen) &&
              locateSnapshotMarker(buf, blen, &start, &version) &&
              collectBacklogRecords(buf, blen, start, out, max, n, entries) == 0;
    free(buf);
    return ok;
}

#define BACKLOG_CHATS 400   /* 104,000 bytes of chat, past the 64 KB buffer */

/* A pause with more records than the 64 KB buffer holds: a log_Pause, 400
 * chat records of the longest text and a log_Resume, with no tick between
 * them, as in a paused game. Ticks after it write them all, in order. */
int run_pause_records_many_fit(void) {
    char           fname[64];
    backlogRecord *recs;
    int            n = 0;
    int            entries = 0;
    int            ticks = 0;
    bool           waited;
    bool           read;
    bool           inOrder = true;

    mkTempPath(fname, sizeof(fname), "pausemanyfit");
    remove(fname);
    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    addBacklogPauseRecord(false);
    for (int i = 0; i < BACKLOG_CHATS; i++) {
        addBacklogChat((uint16_t)i);
    }
    addBacklogPauseRecord(true);
    waited = logHasBacklog();
    /* Until nothing waits, then the tick that writes the last of them. */
    while (logHasBacklog() && ticks < 100) {
        logWriteTick();
        ticks++;
    }
    logWriteTick();
    ticks++;

    logStop();
    logDestroy();
    serverSimDestroy(sim);
    recs = (backlogRecord *)calloc(BACKLOG_CHATS + 16, sizeof(*recs));
    UT_ASSERT_MSG(recs != NULL, "calloc failed");
    read = readBacklogRecords(fname, recs, BACKLOG_CHATS + 16, &n, &entries);
    remove(fname);

    if (read && n == BACKLOG_CHATS + 2) {
        inOrder = recs[0].code == log_Pause &&
                  recs[BACKLOG_CHATS + 1].code == log_Resume;
        for (int i = 0; i < BACKLOG_CHATS && inOrder; i++) {
            inOrder = recs[i + 1].code == log_MessageAll && recs[i + 1].id == i;
        }
    }
    free(recs);

    UT_ASSERT_MSG(waited, "the records fitted the buffer: nothing waited behind it");
    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == BACKLOG_CHATS + 2, "%d records (want %d)", n,
                  BACKLOG_CHATS + 2);
    UT_ASSERT_MSG(inOrder, "the records are not in the order they were added");
    /* startTestLog's tick has an entry too: the player's log_PlayerAccount. */
    UT_ASSERT_MSG(entries == ticks + 1, "%d entries for %d ticks", entries, ticks + 1);
    return 0;
}

#define BACKLOG_ORDER_CHATS 800   /* 208,000 bytes: written off over several ticks */

/* Records added while a backlog is written off go behind it: the file holds
 * them in the order they were added, and each tick writes one entry, no
 * more. */
int run_pause_records_backlog_keeps_order(void) {
    char           fname[64];
    backlogRecord *recs;
    int            n = 0;
    int            entries = 0;
    int            ticks = 0;
    int            added = BACKLOG_ORDER_CHATS;
    bool           waited;
    bool           read;
    bool           inOrder = true;

    mkTempPath(fname, sizeof(fname), "backlogorder");
    remove(fname);
    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    for (int i = 0; i < BACKLOG_ORDER_CHATS; i++) {
        addBacklogChat((uint16_t)i);
    }
    waited = logHasBacklog();
    /* A record or two each tick while the backlog is written off. */
    while (logHasBacklog() && ticks < 100) {
        addBacklogChat((uint16_t)added++);
        if ((ticks & 1) == 0) {
            addBacklogChat((uint16_t)added++);
        }
        logWriteTick();
        ticks++;
    }
    addBacklogChat((uint16_t)added++);
    logWriteTick();
    ticks++;

    logStop();
    logDestroy();
    serverSimDestroy(sim);
    recs = (backlogRecord *)calloc((size_t)added + 16, sizeof(*recs));
    UT_ASSERT_MSG(recs != NULL, "calloc failed");
    read = readBacklogRecords(fname, recs, added + 16, &n, &entries);
    remove(fname);

    if (read && n == added) {
        for (int i = 0; i < added && inOrder; i++) {
            inOrder = recs[i].code == log_MessageAll && recs[i].id == i;
        }
    }
    free(recs);

    UT_ASSERT_MSG(waited, "the records fitted the buffer: nothing waited behind it");
    UT_ASSERT_MSG(ticks >= 4, "the backlog was written in %d ticks", ticks);
    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == added, "%d records (want %d)", n, added);
    UT_ASSERT_MSG(inOrder, "the records are not in the order they were added");
    /* startTestLog's tick has an entry too: the player's log_PlayerAccount. */
    UT_ASSERT_MSG(entries == ticks + 1,
                  "%d entries for %d ticks: the backlog added an entry",
                  entries, ticks + 1);
    return 0;
}

#define FIT_CHATS 245   /* 63,700 bytes of chat: the pause still fits */

/* A pause whose records fit the buffer is written as it always was: one
 * LOG_EVENT entry holding the records as they were added, framed
 * [type][u16 big-endian length][payload], then LOG_QUIT. The bytes expected
 * are built here, record by record, and must be the file's last bytes. */
int run_pause_records_small_unchanged(void) {
    char     fname[64];
    uint8_t *buf = NULL;
    uint8_t *want = NULL;
    size_t   blen = 0;
    size_t   wlen = 0;
    bool     waited;
    bool     extracted;
    bool     same = false;
    PauseRecord r;
    uint8_t  pb[RESUME_RECORD_BYTES];
    int      pn;

    mkTempPath(fname, sizeof(fname), "pausesmall");
    remove(fname);
    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    addBacklogPauseRecord(false);
    for (int i = 0; i < FIT_CHATS; i++) {
        addBacklogChat((uint16_t)i);
    }
    addBacklogPauseRecord(true);
    waited = logHasBacklog();
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);
    extracted = extractLogDat(fname, &buf, &blen);
    remove(fname);

    /* The entry the single-entry path writes, then LOG_QUIT. */
    want = (uint8_t *)malloc(LOG_MEMORY_BUFFER_SIZE + 8);
    UT_ASSERT_MSG(want != NULL, "malloc failed");
    want[wlen++] = LOG_EVENT;
    want[wlen++] = (uint8_t)(FIT_CHATS + 2);
    memset(&r, 0, sizeof(r));
    r.target = PAUSE_RECORD_TARGET_GAME;
    r.who    = SIM_PAUSE_WHO_CONSOLE;
    r.reason = SIM_PAUSE_REASON_MANUAL;
    pn = pauseRecordEncodePause(&r, pb, (int)sizeof(pb));
    want[wlen++] = log_Pause;
    want[wlen++] = 0;
    want[wlen++] = (uint8_t)pn;
    memcpy(want + wlen, pb, (size_t)pn);
    wlen += (size_t)pn;
    for (int i = 0; i < FIT_CHATS; i++) {
        want[wlen++] = log_MessageAll;
        want[wlen++] = 0x01;               /* payload length 257, big-endian: */
        want[wlen++] = 0x01;               /* sender, length byte, 255 of text */
        want[wlen++] = 1;                  /* sender */
        want[wlen++] = 255;                /* text length */
        want[wlen++] = (uint8_t)(i >> 8);
        want[wlen++] = (uint8_t)(i & 0xFF);
        memset(want + wlen, 'x', 253);
        wlen += 253;
    }
    r.lengthMs = 1234u;
    pn = pauseRecordEncodeResume(&r, pb, (int)sizeof(pb));
    want[wlen++] = log_Resume;
    want[wlen++] = 0;
    want[wlen++] = (uint8_t)pn;
    memcpy(want + wlen, pb, (size_t)pn);
    wlen += (size_t)pn;
    want[wlen++] = LOG_QUIT;
    want[wlen++] = LOG_QUIT;

    if (extracted && blen >= wlen) {
        same = memcmp(buf + blen - wlen, want, wlen) == 0;
    }
    free(buf);
    free(want);

    UT_ASSERT_MSG(!waited, "a pause that fits the buffer left records waiting");
    UT_ASSERT_MSG(extracted, "the recording could not be read");
    UT_ASSERT_MSG(same,
                  "the recording does not end with the one entry the pause "
                  "has always been written as (%u bytes expected, file %u)",
                  (unsigned)wlen, (unsigned)blen);
    return 0;
}

/* logStop with a backlog waiting writes every record of it before LOG_QUIT,
 * in order. */
int run_pause_records_stop_writes_backlog(void) {
    char           fname[64];
    backlogRecord *recs;
    int            n = 0;
    int            entries = 0;
    bool           waited;
    bool           read;
    bool           inOrder = true;

    mkTempPath(fname, sizeof(fname), "pausestop");
    remove(fname);
    logSetStopHook(NULL);
    logSetLobbyMode(FALSE);
    ServerSim *sim = startTestLog(fname);
    UT_ASSERT_MSG(sim != NULL, "startTestLog failed");

    addBacklogPauseRecord(false);
    for (int i = 0; i < BACKLOG_CHATS; i++) {
        addBacklogChat((uint16_t)i);
    }
    waited = logHasBacklog();
    logStop();
    bool clearedAtStop = !logHasBacklog();
    logDestroy();
    serverSimDestroy(sim);
    recs = (backlogRecord *)calloc(BACKLOG_CHATS + 16, sizeof(*recs));
    UT_ASSERT_MSG(recs != NULL, "calloc failed");
    read = readBacklogRecords(fname, recs, BACKLOG_CHATS + 16, &n, &entries);
    remove(fname);

    if (read && n == BACKLOG_CHATS + 1) {
        inOrder = recs[0].code == log_Pause;
        for (int i = 0; i < BACKLOG_CHATS && inOrder; i++) {
            inOrder = recs[i + 1].code == log_MessageAll && recs[i + 1].id == i;
        }
    }
    free(recs);

    UT_ASSERT_MSG(waited, "the records fitted the buffer: nothing waited behind it");
    UT_ASSERT_MSG(clearedAtStop, "records still wait after logStop");
    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(n == BACKLOG_CHATS + 1, "%d records (want %d)", n,
                  BACKLOG_CHATS + 1);
    UT_ASSERT_MSG(inOrder, "the records are not in the order they were added");
    /* One of them is startTestLog's tick, with the player's log_PlayerAccount. */
    UT_ASSERT_MSG(entries >= 3, "the records were written in %d entries", entries);
    return 0;
}

/* -------- No periodic snapshot while records of a pause wait -------- */

/* What the walk below keeps of a log.dat, in file order. */
enum {
    WAIT_ITEM_CHAT,          /* a chat record of addBacklogChat, value its place */
    WAIT_ITEM_SNAPSHOT,      /* a LOG_EVENT_SNAPSHOT */
    WAIT_ITEM_SERVER_TICK    /* a log_ServerTick record, value the tick it names */
};

typedef struct {
    uint8_t  kind;
    uint32_t value;
    int      entry;          /* the LOG_EVENT entry it is in, counted from 0 */
} snapshotWaitItem;

/* Adds one item to out. False when out is full. */
static bool addSnapshotWaitItem(snapshotWaitItem *out, int max, int *n,
                                uint8_t kind, uint32_t value, int entry) {
    if (*n >= max) return false;
    out[*n].kind  = kind;
    out[*n].value = value;
    out[*n].entry = entry;
    (*n)++;
    return true;
}

/* The chat records of addBacklogChat (log_MessageAll with a 257-byte
 * payload), the snapshots and the log_ServerTick records of a log.dat from
 * pos, in order. Every other record is stepped over by its framed length.
 * Returns 0 at a clean LOG_QUIT, -1 when the stream does not walk or holds
 * more than max items. */
static int collectSnapshotWaitItems(const uint8_t *buf, size_t len, size_t pos,
                                    snapshotWaitItem *out, int max, int *n) {
    int entry = -1;
    *n = 0;
    while (pos < len) {
        int code = buf[pos++];
        if (code == LOG_QUIT) {
            return 0;
        } else if (code == LOG_NOEVENTS) {
            if (pos + 1 > len) return -1;
            pos += 1;
        } else if (code == LOG_NOEVENTS_LONG) {
            if (pos + 2 > len) return -1;
            pos += 2;
        } else if (code == LOG_EVENT_SNAPSHOT) {
            if (!skipSnapshot(buf, len, &pos)) return -1;
            if (!addSnapshotWaitItem(out, max, n, WAIT_ITEM_SNAPSHOT, 0, entry)) {
                return -1;
            }
        } else if (code == LOG_EVENT || code == LOG_EVENT_LONG) {
            int count;
            entry++;
            if (code == LOG_EVENT) {
                if (pos + 1 > len) return -1;
                count = buf[pos];
                pos += 1;
            } else {
                if (pos + 2 > len) return -1;
                count = (buf[pos + 1] << 8) | buf[pos];
                pos += 2;
            }
            for (int i = 0; i < count; i++) {
                if (pos + 3 > len) return -1;
                int ev = buf[pos];
                int plen = (buf[pos + 1] << 8) | buf[pos + 2];
                pos += 3;
                if (pos + (size_t)plen > len) return -1;
                if (ev == log_MessageAll && plen == 257) {
                    uint32_t id = (uint32_t)((buf[pos + 2] << 8) | buf[pos + 3]);
                    if (!addSnapshotWaitItem(out, max, n, WAIT_ITEM_CHAT, id, entry)) {
                        return -1;
                    }
                } else if (ev == log_ServerTick && plen == 4) {
                    uint32_t t = ((uint32_t)buf[pos] << 24) |
                                 ((uint32_t)buf[pos + 1] << 16) |
                                 ((uint32_t)buf[pos + 2] << 8) |
                                 (uint32_t)buf[pos + 3];
                    if (!addSnapshotWaitItem(out, max, n, WAIT_ITEM_SERVER_TICK, t,
                                             entry)) {
                        return -1;
                    }
                }
                pos += (size_t)plen;
            }
        } else {
            return -1;
        }
    }
    return -1;
}

#define WAIT_SNAPSHOT_CHATS BACKLOG_ORDER_CHATS  /* 208,000 bytes: four entries */

/* A recorded game whose tick reaches a multiple of FULL_SYNC_INTERVAL while
 * the records of a long pause still wait behind the 64 KB buffer. The server
 * writes no periodic snapshot and no log_ServerTick for that multiple: the
 * first snapshot after the records is the next multiple's, written once
 * nothing waits. The records are all there, in order, with no snapshot among
 * them.
 *
 * The game runs from its start to the frame before the first multiple (about
 * 125 frames), so the tick is reached by playing, not set. The chat records
 * are added there with no frame between them, as in a paused game. */
int run_pause_records_no_snapshot_while_waiting(void) {
    ReplayHarness     h;
    snapshotWaitItem *items = NULL;
    uint8_t          *buf = NULL;
    size_t            blen = 0;
    size_t            start = 0;
    uint8_t           version = 0;
    uint32_t          multiple;
    uint32_t          nextMultiple;
    int               n = 0;
    int               frames = 0;
    int               maxItems = WAIT_SNAPSHOT_CHATS + 256;
    bool              started;
    bool              crossed = false;
    bool              waitedAtMultiple = false;
    bool              reachedNext = false;
    bool              emptyAtNext = false;
    bool              recorded = false;
    bool              read = false;

    memset(&h, 0, sizeof(h));
    logSetStopHook(NULL);
    started = replayHarnessStartRecording(&h, "noSnapshotWhileWaiting", "Tester");
    if (!started) {
        replayHarnessStop(&h);
    }
    UT_ASSERT_MSG(started, "the game could not be recorded");

    multiple = (serverSimGetTick(h.sim) / FULL_SYNC_INTERVAL + 1u) * FULL_SYNC_INTERVAL;
    nextMultiple = multiple + FULL_SYNC_INTERVAL;

    /* Frames up to the one before the frame that runs the multiple. */
    while (serverSimGetTick(h.sim) + 2u < multiple && frames < 1000) {
        serverSimTick(h.sim);
        frames++;
    }

    /* The records of a long pause, added with no tick between them. */
    for (int i = 0; i < WAIT_SNAPSHOT_CHATS; i++) {
        addBacklogChat((uint16_t)i);
    }

    /* Frames through the multiple, and on through the next one. A frame runs
     * ticks t and t + 1, and the recording pass runs on one of them. */
    while (frames < 2000) {
        uint32_t t = serverSimGetTick(h.sim);
        if (t > nextMultiple) {
            break;
        }
        if (t <= multiple && multiple < t + 2u) {
            crossed = true;
            waitedAtMultiple = logHasBacklog();
        }
        if (t <= nextMultiple && nextMultiple < t + 2u) {
            reachedNext = true;
            emptyAtNext = !logHasBacklog();
        }
        serverSimTick(h.sim);
        frames++;
    }

    recorded = replayHarnessStopRecording(&h);
    items = (snapshotWaitItem *)calloc((size_t)maxItems, sizeof(*items));
    if (recorded && items != NULL) {
        read = extractLogDat(h.path, &buf, &blen) &&
               locateSnapshotMarker(buf, blen, &start, &version) &&
               collectSnapshotWaitItems(buf, blen, start, items, maxItems, &n) == 0;
    }
    free(buf);
    replayHarnessStop(&h);

    /* What the file holds. */
    int      firstChat = -1;
    int      lastChat = -1;
    int      chats = 0;
    bool     inOrder = true;
    int      snapshotsAmong = 0;
    int      snapshotAfter = -1;
    bool     snapshotAfterNamed = false;
    uint32_t snapshotAfterTick = 0;
    bool     serverTickAtMultiple = false;
    for (int i = 0; read && i < n; i++) {
        if (items[i].kind == WAIT_ITEM_CHAT) {
            if (firstChat < 0) firstChat = i;
            lastChat = i;
            if (items[i].value != (uint32_t)chats) inOrder = false;
            chats++;
        } else if (items[i].kind == WAIT_ITEM_SERVER_TICK &&
                   items[i].value == multiple) {
            serverTickAtMultiple = true;
        }
    }
    for (int i = firstChat + 1; read && firstChat >= 0 && i < lastChat; i++) {
        if (items[i].kind == WAIT_ITEM_SNAPSHOT) snapshotsAmong++;
    }
    for (int i = lastChat + 1; read && lastChat >= 0 && i < n; i++) {
        if (snapshotAfter < 0) {
            if (items[i].kind == WAIT_ITEM_SNAPSHOT) snapshotAfter = i;
        } else if (items[i].kind == WAIT_ITEM_SERVER_TICK) {
            /* The log_ServerTick of the snapshot's own tick follows it. */
            snapshotAfterNamed = true;
            snapshotAfterTick = items[i].value;
            break;
        }
    }
    int chatEntries = (firstChat >= 0) ? items[lastChat].entry - items[firstChat].entry + 1 : 0;
    free(items);

    UT_ASSERT_MSG(crossed, "the game never ran tick %u", (unsigned)multiple);
    UT_ASSERT_MSG(waitedAtMultiple,
                  "nothing waited at tick %u, so no snapshot there had to be "
                  "left out", (unsigned)multiple);
    UT_ASSERT_MSG(reachedNext, "the game never ran tick %u", (unsigned)nextMultiple);
    UT_ASSERT_MSG(emptyAtNext, "records still waited at tick %u",
                  (unsigned)nextMultiple);
    UT_ASSERT_MSG(recorded, "the recording could not be closed");
    UT_ASSERT_MSG(read, "the recording does not walk");
    UT_ASSERT_MSG(chats == WAIT_SNAPSHOT_CHATS, "%d chat records (want %d)",
                  chats, WAIT_SNAPSHOT_CHATS);
    UT_ASSERT_MSG(inOrder, "the chat records are not in the order they were added");
    UT_ASSERT_MSG(chatEntries >= 3, "the chat records were written in %d entries "
                  "(want 3 or more)", chatEntries);
    UT_ASSERT_MSG(snapshotsAmong == 0,
                  "%d snapshots among the chat records", snapshotsAmong);
    UT_ASSERT_MSG(!serverTickAtMultiple,
                  "a log_ServerTick names tick %u, where records still waited",
                  (unsigned)multiple);
    UT_ASSERT_MSG(snapshotAfter >= 0, "no snapshot after the chat records");
    UT_ASSERT_MSG(snapshotAfterNamed, "no log_ServerTick after that snapshot");
    UT_ASSERT_MSG(snapshotAfterTick == nextMultiple,
                  "the first snapshot after the chat records is for tick %u "
                  "(want %u, the first multiple of %d after nothing waits)",
                  (unsigned)snapshotAfterTick, (unsigned)nextMultiple,
                  FULL_SYNC_INTERVAL);
    return 0;
}

/* ================================================================
 * log_BotHostData (bothost_record.h): the bot placement's records.
 * ================================================================ */

/* Every log_BotHostData record in a log, in order. Returns the count, or -1
 * when the stream does not walk. */
static int collectBotHostRecords(const uint8_t *buf, size_t len, size_t pos,
                                 BotHostRecord *out, int max) {
    int n = 0;
    while (pos < len) {
        int code = buf[pos++];
        if (code == LOG_QUIT) {
            return n;
        } else if (code == LOG_NOEVENTS) {
            pos += 1;
        } else if (code == LOG_NOEVENTS_LONG) {
            pos += 2;
        } else if (code == LOG_EVENT_SNAPSHOT) {
            if (!skipSnapshot(buf, len, &pos)) return -1;
        } else if (code == LOG_EVENT || code == LOG_EVENT_LONG) {
            int count;
            if (code == LOG_EVENT) {
                if (pos + 1 > len) return -1;
                count = buf[pos];
                pos += 1;
            } else {
                if (pos + 2 > len) return -1;
                count = (buf[pos + 1] << 8) | buf[pos];
                pos += 2;
            }
            for (int i = 0; i < count; i++) {
                if (pos + 3 > len) return -1;
                int ev = buf[pos];
                int plen = (buf[pos + 1] << 8) | buf[pos + 2];
                pos += 3;
                if (pos + (size_t)plen > len) return -1;
                if (ev == log_BotHostData) {
                    if (n < max && !botHostRecordDecode(buf + pos, plen, &out[n])) {
                        return -1;
                    }
                    n++;
                }
                pos += (size_t)plen;
            }
        } else {
            return -1;
        }
    }
    return -1;
}

/* The four kinds the server writes, as it fills them. */
static int bothostSampleRecords(BotHostRecord *r) {
    memset(r, 0, 4 * sizeof(*r));
    r[0].kind = BOTHOST_RECORD_HOST;
    r[0].host = 1;
    r[0].player = 3;
    strcpy(r[0].name, "Bot Host A");
    r[1].kind = BOTHOST_RECORD_PROBE;
    r[1].host = 1;
    r[1].bots = 4; r[1].slots = 6; r[1].limit = BOTHOST_RECORD_NONE;
    r[1].thinks = 200; r[1].overruns = 9; r[1].flags = BOTHOST_RECORD_PROBE_BAD;
    r[1].badProbes = 24; r[1].probes = 30;
    r[2].kind = BOTHOST_RECORD_READING;
    r[2].host = 0;
    r[2].freePct = 35; r[2].botCpu = 22; r[2].bots = 3;
    r[2].flags = BOTHOST_RECORD_READING_RAN;
    r[3].kind = BOTHOST_RECORD_DECISION;
    r[3].host = 1;
    r[3].decision = BOTHOST_DECISION_CUT;
    r[3].limitBefore = BOTHOST_RECORD_NONE; r[3].limitAfter = 3;
    r[3].badProbes = 24; r[3].probes = 30;
    r[3].flags = BOTHOST_RECORD_DEC_COST | BOTHOST_RECORD_DEC_FREE;
    r[3].predictedTenths = -12; r[3].costTenths = 55; r[3].freeAvgTenths = 43;
    r[3].lowestClean = 20; r[3].highestBad = 8;
    r[3].seat = BOTHOST_RECORD_NONE; r[3].toHost = BOTHOST_RECORD_NONE;
    strcpy(r[3].reason, "overruns");
    for (int i = 0; i < 4; i++) r[i].version = BOTHOST_RECORD_VERSION;
    return 4;
}

/* Each record kind goes into the round log and comes back with every
 * field; the walk checks each framed length against its decode; the
 * client's replay reader decodes the file with the records in it. */
int run_log_roundtrip_bothost_data(void) {
    char fname[64];
    BotHostRecord rec[4], back[8];
    uint8_t payload[BOTHOST_RECORD_MAX_BYTES];
    int n = bothostSampleRecords(rec);

    mkTempPath(fname, sizeof(fname), "bothostdata");
    remove(fname);
    ServerSim *sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");
    logSetStopHook(NULL);
    logCreate();
    UT_ASSERT_MSG(logStart(fname, sim, 0, MAX_TANKS, FALSE), "logStart failed");
    for (int i = 0; i < n; i++) {
        int len = botHostRecordEncode(&rec[i], payload, (int)sizeof(payload));
        UT_ASSERT_MSG(len > 0, "record %d did not encode", i);
        logAddEvent(log_BotHostData, 0, 0, 0, 0, (unsigned short)len,
                    (char *)payload);
    }
    logWriteTick();
    logStop();
    logDestroy();
    serverSimDestroy(sim);

    uint8_t *buf = NULL;
    size_t   blen = 0;
    UT_ASSERT_MSG(extractLogDat(fname, &buf, &blen), "extractLogDat failed");
    size_t  blockStart = 0;
    uint8_t version    = 0;
    UT_ASSERT_MSG(locateSnapshotMarker(buf, blen, &blockStart, &version),
                  "header parse failed");
    uint8_t got[64];
    int     nGot = 0, nSnap = 0;
    int rc = walkLog(buf, blen, blockStart, got, &nGot, (int)sizeof(got),
                     &nSnap, NULL);
    int nBack = collectBotHostRecords(buf, blen, blockStart, back, 8);
    free(buf);
    UT_ASSERT_MSG(rc == 0, "walkLog rc=%d", rc);
    UT_ASSERT_MSG(nBack == n, "%d log_BotHostData records (want %d)", nBack, n);
    for (int i = 0; i < n; i++) {
        UT_ASSERT_MSG(memcmp(&back[i], &rec[i], sizeof(rec[i])) == 0,
                      "record %d differs", i);
    }

    ReplayWorld    *world = (ReplayWorld *)malloc(sizeof(*world));
    ReplayFileInfo  info;
    UT_ASSERT_MSG(world != NULL, "out of memory");
    bool decoded = replayHarnessDecodeFile(fname, world, &info);
    free(world);
    remove(fname);
    UT_ASSERT_MSG(decoded, "the replay reader could not decode the file");
    return 0;
}

/* One recorded round of `frames` frames. Each frame calls
 * serverBotHostRecordPut `puts` times; *written counts the calls that
 * wrote. Returns its log.dat (the caller frees *buf). */
static bool recordBotHostRound(const char *tag, int puts, uint32_t frames,
                               uint8_t **buf, size_t *blen, int *written) {
    ReplayHarness h;
    BotHostRecord rec[4];
    bothostSampleRecords(rec);
    memset(&h, 0, sizeof(h));
    *buf = NULL;
    *blen = 0;
    *written = 0;
    bolo_srand(0x0B0705u);
    if (!replayHarnessPrepare(&h, tag, "Tester")) {
        replayHarnessStop(&h);
        return false;
    }
    h.sim->timeCreated = 1700000000u;
    if (!replayHarnessBeginRecording(&h)) {
        replayHarnessStop(&h);
        return false;
    }
    logSetStopHook(NULL);
    for (uint32_t frame = 1; frame <= frames; frame++) {
        /* Before the tick: the tick writes the events added before it. */
        for (int k = 0; k < puts; k++) {
            if (serverBotHostRecordPut(&rec[k % 4])) (*written)++;
        }
        replayHarnessTick(&h, 2);
    }
    bool stopped = replayHarnessStopRecording(&h);
    bool extracted = stopped && extractLogDat(h.path, buf, blen);
    replayHarnessStop(&h);
    remove(h.path);
    return extracted;
}

/* With the option off the server writes no record, and the log is byte for
 * byte the log of the same round with no record calls. With it on, every
 * call writes one. */
int run_bothost_record_off_writes_nothing(void) {
    uint8_t *plain = NULL, *off = NULL, *on = NULL;
    size_t   plainLen = 0, offLen = 0, onLen = 0;
    int      written = 0;
    BotHostRecord back[64];

    transportUdpServerSetBotHostRecord(false);
    UT_ASSERT(recordBotHostRound("bhrec_plain", 0, 120, &plain, &plainLen, &written));
    UT_ASSERT(recordBotHostRound("bhrec_off", 3, 120, &off, &offLen, &written));
    UT_ASSERT_MSG(written == 0, "%d records written with the option off", written);
    UT_ASSERT_MSG(offLen == plainLen && memcmp(off, plain, plainLen) == 0,
                  "the log with the option off differs (%u and %u bytes)",
                  (unsigned)offLen, (unsigned)plainLen);
    free(plain);
    free(off);

    /* Outside a recording the option on writes nothing either. */
    transportUdpServerSetBotHostRecord(true);
    {
        BotHostRecord r[4];
        bothostSampleRecords(r);
        UT_ASSERT(!serverBotHostRecordPut(&r[0]));
    }
    bool ok = recordBotHostRound("bhrec_on", 1, 40, &on, &onLen, &written);
    transportUdpServerSetBotHostRecord(false);
    UT_ASSERT(ok);
    UT_ASSERT_MSG(written == 40, "%d records written with the option on", written);
    {
        size_t  blockStart = 0;
        uint8_t version    = 0;
        int     n;
        UT_ASSERT(locateSnapshotMarker(on, onLen, &blockStart, &version));
        n = collectBotHostRecords(on, onLen, blockStart, back, 64);
        free(on);
        UT_ASSERT_MSG(n == 40, "%d log_BotHostData records in the log", n);
    }
    return 0;
}

/* -bothost-nomove: the overrun check's "would move" decision goes into the
 * round log as decision 7 with its seat, place and numbers. */
int run_bot_host_nomove_would_move_record(void) {
    ReplayHarness h;
    BotHostRecord r, back[16];
    BotHostNoMove nm;
    uint8_t *buf = NULL;
    size_t   blen = 0;
    int      written = 0, n, i, found = 0;

    botHostNoMoveInit(&nm, true);
    memset(&r, 0, sizeof(r));
    r.version = BOTHOST_RECORD_VERSION;
    r.kind = BOTHOST_RECORD_DECISION;
    r.host = 1;
    r.decision = (uint8_t)botHostNoMoveOverrunDecision(&nm, true);
    UT_ASSERT(r.decision == BOTHOST_DECISION_WOULD_MOVE);
    r.limitBefore = BOTHOST_RECORD_NONE; r.limitAfter = 3;
    r.badProbes = 24; r.probes = 30;
    r.flags = BOTHOST_RECORD_DEC_COST | BOTHOST_RECORD_DEC_FREE;
    r.predictedTenths = 120; r.costTenths = 50; r.freeAvgTenths = 170;
    r.lowestClean = 15; r.highestBad = 9;
    r.seat = 4; r.toHost = 0;
    strcpy(r.reason, "would move (moves off)");

    memset(&h, 0, sizeof(h));
    bolo_srand(0x0B0707u);
    UT_ASSERT(replayHarnessPrepare(&h, "bhnomove", "Tester"));
    h.sim->timeCreated = 1700000000u;
    UT_ASSERT(replayHarnessBeginRecording(&h));
    logSetStopHook(NULL);
    transportUdpServerSetBotHostRecord(true);
    for (i = 0; i < 10; i++) {
        if (i == 3 && serverBotHostRecordPut(&r)) written++;
        replayHarnessTick(&h, 2);
    }
    transportUdpServerSetBotHostRecord(false);
    UT_ASSERT(replayHarnessStopRecording(&h));
    UT_ASSERT(extractLogDat(h.path, &buf, &blen));
    replayHarnessStop(&h);
    remove(h.path);
    UT_ASSERT_MSG(written == 1, "%d records written", written);
    {
        size_t  blockStart = 0;
        uint8_t version    = 0;
        UT_ASSERT(locateSnapshotMarker(buf, blen, &blockStart, &version));
        n = collectBotHostRecords(buf, blen, blockStart, back, 16);
    }
    free(buf);
    UT_ASSERT_MSG(n == 1, "%d log_BotHostData records", n);
    for (i = 0; i < n; i++) {
        if (back[i].kind == BOTHOST_RECORD_DECISION &&
            back[i].decision == BOTHOST_DECISION_WOULD_MOVE &&
            back[i].seat == 4 && back[i].toHost == 0 &&
            back[i].predictedTenths == 120 &&
            strcmp(back[i].reason, "would move (moves off)") == 0) {
            found++;
        }
    }
    UT_ASSERT(found == 1);
    return 0;
}

/* A version 2 record with bots on the server and on two Bot Hosts: the host
 * bytes and the host table encode after the bots, a name used twice is in
 * the table once, and the record decodes to the same hosts. */
static void overrunHostTestRecord(OverrunRecord *rec) {
    memset(rec, 0, sizeof(*rec));
    rec->version = OVERRUN_RECORD_VERSION;
    rec->flags = OVERRUN_RECORD_FLAG_BOTS;
    rec->roundFrames = 1500u;
    rec->botCount = 4;
    for (int i = 0; i < 4; i++) {
        rec->bots[i].player = (uint8_t)(i + 1);
        rec->bots[i].last = (uint16_t)(20 + i);
        rec->bots[i].peak = (uint16_t)(200 + i);
        rec->bots[i].overruns = (uint32_t)i;
        rec->bots[i].thinks = 1000u + (uint32_t)i;
    }
    rec->bots[0].host = (uint8_t)OVERRUN_RECORD_HOST_SERVER;
    rec->bots[1].host = overrunRecordHostPlace(rec, "Alice");
    rec->bots[2].host = overrunRecordHostPlace(rec, "Bob");
    rec->bots[3].host = overrunRecordHostPlace(rec, "Alice");
}

int run_overrun_record_hosts(void) {
    OverrunRecord rec;
    OverrunRecord back;
    uint8_t payload[OVERRUN_RECORD_MAX_BYTES];
    int len;
    int tail;

    overrunHostTestRecord(&rec);
    UT_ASSERT(rec.hostCount == 2);
    UT_ASSERT(rec.bots[1].host == 1 && rec.bots[2].host == 2 && rec.bots[3].host == 1);

    len = overrunRecordEncode(&rec, payload, (int)sizeof(payload));
    tail = OVERRUN_RECORD_HEAD_BYTES + 4 * OVERRUN_RECORD_BOT_BYTES;
    UT_ASSERT_MSG(len == tail + 4 + 1 + (1 + 5) + (1 + 3), "encoded %d bytes", len);
    UT_ASSERT(payload[0] == 2);
    /* The host bytes, the count, then each name as a length and its bytes. */
    UT_ASSERT(payload[tail] == 0 && payload[tail + 1] == 1 &&
              payload[tail + 2] == 2 && payload[tail + 3] == 1);
    UT_ASSERT(payload[tail + 4] == 2);
    UT_ASSERT(payload[tail + 5] == 5 && memcmp(payload + tail + 6, "Alice", 5) == 0);
    UT_ASSERT(payload[tail + 11] == 3 && memcmp(payload + tail + 12, "Bob", 3) == 0);
    UT_ASSERT(overrunRecordEncode(&rec, payload, len - 1) == 0);

    UT_ASSERT(overrunRecordDecode(payload, len, &back));
    UT_ASSERT_MSG(memcmp(&back, &rec, sizeof(rec)) == 0,
                  "the decoded record differs from the one written");
    UT_ASSERT(overrunRecordBotOnServer(&back.bots[0]));
    UT_ASSERT(overrunRecordBotHostName(&back, &back.bots[0]) == NULL);
    UT_ASSERT(!overrunRecordBotOnServer(&back.bots[1]));
    UT_ASSERT(strcmp(overrunRecordBotHostName(&back, &back.bots[1]), "Alice") == 0);
    UT_ASSERT(strcmp(overrunRecordBotHostName(&back, &back.bots[2]), "Bob") == 0);
    UT_ASSERT(strcmp(overrunRecordBotHostName(&back, &back.bots[3]), "Alice") == 0);

    /* A cut host table: the bots stay, every host is not known. */
    UT_ASSERT(overrunRecordDecode(payload, len - 1, &back));
    UT_ASSERT(back.botCount == 4 && back.hostCount == 0);
    UT_ASSERT(back.hostNames[0][0] == '\0');
    for (int i = 0; i < 4; i++) {
        UT_ASSERT(back.bots[i].host == OVERRUN_RECORD_HOST_NONE);
        UT_ASSERT(!overrunRecordBotOnServer(&back.bots[i]));
    }
    /* Only the host bytes there: not known either. */
    UT_ASSERT(overrunRecordDecode(payload, tail + 4, &back));
    UT_ASSERT(back.botCount == 4 && back.bots[0].host == OVERRUN_RECORD_HOST_NONE);

    /* A host byte past the table reads as not known; the others stay. */
    payload[tail + 2] = 9;
    UT_ASSERT(overrunRecordDecode(payload, len, &back));
    UT_ASSERT(back.bots[2].host == OVERRUN_RECORD_HOST_NONE);
    UT_ASSERT(overrunRecordBotHostName(&back, &back.bots[2]) == NULL);
    UT_ASSERT(back.bots[1].host == 1 && back.bots[3].host == 1);

    /* A host table count past the most there can be: not known. */
    payload[tail + 2] = 2;
    payload[tail + 4] = OVERRUN_RECORD_MAX_HOSTS + 1;
    UT_ASSERT(overrunRecordDecode(payload, len, &back));
    UT_ASSERT(back.hostCount == 0 && back.bots[1].host == OVERRUN_RECORD_HOST_NONE);

    /* The encoder writes a host byte past the table as not known. */
    overrunHostTestRecord(&rec);
    rec.bots[2].host = 7;
    len = overrunRecordEncode(&rec, payload, (int)sizeof(payload));
    UT_ASSERT(len > 0 && payload[tail + 2] == OVERRUN_RECORD_HOST_NONE);
    return 0;
}

/* A version 1 record (no host bytes) decodes with every host not known,
 * so the viewer's Host column is blank; bytes after its bots are left. */
int run_overrun_record_v1_hosts(void) {
    OverrunRecord rec;
    OverrunRecord back;
    uint8_t payload[OVERRUN_RECORD_MAX_BYTES];
    int len;
    int v1Len;

    overrunHostTestRecord(&rec);
    len = overrunRecordEncode(&rec, payload, (int)sizeof(payload));
    UT_ASSERT(len > 0);
    payload[0] = 1;
    v1Len = OVERRUN_RECORD_HEAD_BYTES + 4 * OVERRUN_RECORD_BOT_BYTES;
    for (int pass = 0; pass < 2; pass++) {
        /* Pass 0: a version 1 record as it was written. Pass 1: the same
         * with bytes after it, which a version 1 reader skips. */
        UT_ASSERT(overrunRecordDecode(payload, pass == 0 ? v1Len : len, &back));
        UT_ASSERT(back.version == 1 && back.botCount == 4 && back.hostCount == 0);
        UT_ASSERT(back.bots[3].player == 4 && back.bots[3].thinks == 1003u);
        for (int i = 0; i < 4; i++) {
            UT_ASSERT(back.bots[i].host == OVERRUN_RECORD_HOST_NONE);
            UT_ASSERT(!overrunRecordBotOnServer(&back.bots[i]));
            UT_ASSERT(overrunRecordBotHostName(&back, &back.bots[i]) == NULL);
        }
    }
    return 0;
}

/* overrunRecordHostPlace: a name used again shares its place, an empty name
 * or a full table gives not known, and a long name is cut to 31 bytes. */
int run_overrun_record_host_place(void) {
    OverrunRecord rec;
    char name[64];
    char longA[48];
    char longB[48];

    memset(&rec, 0, sizeof(rec));
    UT_ASSERT(overrunRecordHostPlace(&rec, "") == OVERRUN_RECORD_HOST_NONE);
    UT_ASSERT(overrunRecordHostPlace(&rec, NULL) == OVERRUN_RECORD_HOST_NONE);
    UT_ASSERT(overrunRecordHostPlace(NULL, "x") == OVERRUN_RECORD_HOST_NONE);
    UT_ASSERT(rec.hostCount == 0);

    memset(longA, 'a', 40);
    longA[40] = '\0';
    memcpy(longB, longA, sizeof(longA));
    longB[35] = 'b';   /* past the 31 bytes kept */
    UT_ASSERT(overrunRecordHostPlace(&rec, longA) == 1);
    UT_ASSERT(strlen(rec.hostNames[0]) == OVERRUN_RECORD_HOST_NAME_LEN - 1);
    UT_ASSERT(overrunRecordHostPlace(&rec, longB) == 1);
    UT_ASSERT(rec.hostCount == 1);

    for (int i = 1; i < OVERRUN_RECORD_MAX_HOSTS; i++) {
        snprintf(name, sizeof(name), "host%d", i);
        UT_ASSERT(overrunRecordHostPlace(&rec, name) == (uint8_t)(i + 1));
    }
    UT_ASSERT(rec.hostCount == OVERRUN_RECORD_MAX_HOSTS);
    UT_ASSERT(overrunRecordHostPlace(&rec, "one more") == OVERRUN_RECORD_HOST_NONE);
    UT_ASSERT(overrunRecordHostPlace(&rec, "host5") == 6);
    UT_ASSERT(rec.hostCount == OVERRUN_RECORD_MAX_HOSTS);
    return 0;
}

/* System Info and the Log Viewer group the bots by host: the server first,
 * then the host table in order, then the bots whose host is not known. */
int run_overrun_record_sections(void) {
    OverrunRecord rec;
    OverrunRecord back;
    uint8_t payload[OVERRUN_RECORD_MAX_BYTES];
    uint8_t keys[OVERRUN_RECORD_MAX_SECTIONS];
    int len;
    int n;

    overrunHostTestRecord(&rec);   /* hosts 0, Alice, Bob, Alice */
    n = overrunRecordSections(&rec, keys, OVERRUN_RECORD_MAX_SECTIONS);
    UT_ASSERT_MSG(n == 3, "%d sections", n);
    UT_ASSERT(keys[0] == OVERRUN_RECORD_HOST_SERVER && keys[1] == 1 && keys[2] == 2);
    UT_ASSERT(overrunRecordBotInSection(&rec, &rec.bots[0], OVERRUN_RECORD_HOST_SERVER));
    UT_ASSERT(!overrunRecordBotInSection(&rec, &rec.bots[0], 1));
    UT_ASSERT(overrunRecordBotInSection(&rec, &rec.bots[1], 1));
    UT_ASSERT(overrunRecordBotInSection(&rec, &rec.bots[3], 1));
    UT_ASSERT(overrunRecordBotInSection(&rec, &rec.bots[2], 2));
    UT_ASSERT(!overrunRecordBotInSection(&rec, &rec.bots[2], 1));
    UT_ASSERT(!overrunRecordBotInSection(NULL, &rec.bots[0], 0));
    UT_ASSERT(!overrunRecordBotInSection(&rec, NULL, 0));

    /* The cap is kept. */
    UT_ASSERT(overrunRecordSections(&rec, keys, 2) == 2);
    UT_ASSERT(keys[0] == OVERRUN_RECORD_HOST_SERVER && keys[1] == 1);
    UT_ASSERT(overrunRecordSections(&rec, keys, 0) == 0);
    UT_ASSERT(overrunRecordSections(NULL, keys, 4) == 0);
    UT_ASSERT(overrunRecordSections(&rec, NULL, 4) == 0);

    /* No bot on the server: the hosts only, in table order. */
    rec.bots[0].host = 2;
    n = overrunRecordSections(&rec, keys, OVERRUN_RECORD_MAX_SECTIONS);
    UT_ASSERT(n == 2 && keys[0] == 1 && keys[1] == 2);

    /* Unknown hosts and bytes past the table go last, in one section. */
    rec.bots[0].host = OVERRUN_RECORD_HOST_SERVER;
    rec.bots[2].host = OVERRUN_RECORD_HOST_NONE;
    rec.bots[3].host = 9;
    n = overrunRecordSections(&rec, keys, OVERRUN_RECORD_MAX_SECTIONS);
    UT_ASSERT_MSG(n == 3, "%d sections", n);
    UT_ASSERT(keys[0] == OVERRUN_RECORD_HOST_SERVER && keys[1] == 1);
    UT_ASSERT(keys[2] == OVERRUN_RECORD_HOST_NONE);
    UT_ASSERT(overrunRecordBotInSection(&rec, &rec.bots[2], OVERRUN_RECORD_HOST_NONE));
    UT_ASSERT(overrunRecordBotInSection(&rec, &rec.bots[3], OVERRUN_RECORD_HOST_NONE));
    UT_ASSERT(!overrunRecordBotInSection(&rec, &rec.bots[3], 9));

    /* No host known for any bot: one plain list. */
    for (int i = 0; i < 4; i++) rec.bots[i].host = OVERRUN_RECORD_HOST_NONE;
    UT_ASSERT(overrunRecordSections(&rec, keys, OVERRUN_RECORD_MAX_SECTIONS) == 0);
    rec.botCount = 0;
    UT_ASSERT(overrunRecordSections(&rec, keys, OVERRUN_RECORD_MAX_SECTIONS) == 0);

    /* A version 1 record has no hosts: one plain list. */
    overrunHostTestRecord(&rec);
    len = overrunRecordEncode(&rec, payload, (int)sizeof(payload));
    UT_ASSERT(len > 0);
    payload[0] = 1;
    UT_ASSERT(overrunRecordDecode(payload,
                                  OVERRUN_RECORD_HEAD_BYTES + 4 * OVERRUN_RECORD_BOT_BYTES,
                                  &back));
    UT_ASSERT(overrunRecordSections(&back, keys, OVERRUN_RECORD_MAX_SECTIONS) == 0);
    return 0;
}
