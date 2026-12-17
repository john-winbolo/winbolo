/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Bot Host brain recordings: the merge of a host's .hbr files into the
 * server's brainrec.btr, the path checks the upload and cleardebug use,
 * and the CTRL_BOT_HOST_REC wire message.
 *
 * The server's own recorder (brainRecordTick) writes the .btr files here,
 * so they have the frame layout of the version this build writes. A plan
 * says, per frame, which bot slots run on the host (the hosted marker, its
 * gen and the last input the server took) and which run on the server.
 * Each host record carries its own input sequence as its thinkMs, so the
 * merged file says which record filled which frame. A local body must
 * come through the merge as the recorder wrote it.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <zlib.h>

#include "global.h"
#include "brain_record.h"
#include "brain_record_host.h"
#include "brain_record_walk.h"
#include "client_sim.h"
#include "server_sim.h"
#include "server_sim_internal.h" /* lobbyPlayers, lastProcessedInput */
#include "control_event.h"
#include "transport_control_codec.h"
#include "bulk_transfer.h"
#include "transport_udp_server_internal.h" /* serverBotRecPiece, udpServer */
#include "channel_mux.h"     /* channelMuxInit, CHANNEL_CONTROL */
#include "input_packet.h"   /* TankSnapshot ... PillSnapshot sizes */
#include "test_harness.h"

/* One bot of a recorded frame, as the plan wants it. */
typedef struct {
    uint8_t  slot;
    bool     hosted;
    uint16_t gen;        /* hosted marker */
    uint32_t lpi;        /* hosted marker: the last input the server took */
} TbrBot;

static bool tbrWrite(BrainRecOut *f, const void *p, size_t n) {
    return n == 0 || brainRecOutWrite(f, p, n);
}

/* Fills bots[0..n-1] (slot already set) for frame number frame. */
typedef void (*TbrPlanFn)(int frame, TbrBot *bots, int n);

/* This frame's plan by slot, for the recorder's hosted-bot hook. */
static TbrBot g_tbrPlan[MAX_TANKS];

static bool tbrHostedHook(BYTE slot, uint16_t *placeGen, char *hostName) {
    if (slot >= MAX_TANKS || !g_tbrPlan[slot].hosted) return false;
    *placeGen = g_tbrPlan[slot].gen;
    SDL_strlcpy(hostName, "testhost", 32);
    return true;
}

/* Record frames frames of a game into dir/brainrec.btr with the server's
 * recorder. slots[] (ascending) are the bot slots; plan says per frame
 * which of them are hosted. A slot not in slots[] is no bot, so it has no
 * entry (slot 0 is the human player ut_make_running_sim adds). */
static bool tbrRecord(const char *dir, const uint8_t *slots, int n,
                      int frames, TbrPlanFn plan) {
    ServerSim *sim = ut_make_running_sim("Player0");
    TbrBot bots[MAX_TANKS];
    int f, k;
    if (sim == NULL) return false;
    if (n > MAX_TANKS || !SDL_CreateDirectory(dir)) {
        serverSimDestroy(sim);
        return false;
    }
    for (k = 0; k < n; k++) {
        char name[16];
        snprintf(name, sizeof(name), "Bot%u", (unsigned)slots[k]);
        if (slots[k] != 0) serverSimAddPlayer(sim, slots[k], name, false);
        sim->lobbyPlayers[slots[k]].isBot = true;
    }
    brainRecordSetHostedInfoFn(tbrHostedHook);
    brainRecordSetSessionDir(dir);
    brainRecordSetEnabled(true);
    for (f = 0; f < frames; f++) {
        memset(bots, 0, sizeof(bots));
        memset(g_tbrPlan, 0, sizeof(g_tbrPlan));
        for (k = 0; k < n; k++) bots[k].slot = slots[k];
        plan(f, bots, n);
        for (k = 0; k < n; k++) g_tbrPlan[slots[k]] = bots[k];
        serverSimTick(sim);
        for (k = 0; k < n; k++) {
            if (bots[k].hosted) sim->lastProcessedInput[slots[k]] = bots[k].lpi;
        }
        brainRecordTick(sim);
    }
    brainRecordEndGame();
    brainRecordSetEnabled(false);
    brainRecordSetSessionDir(NULL);
    brainRecordSetHostedInfoFn(NULL);
    memset(g_tbrPlan, 0, sizeof(g_tbrPlan));
    serverSimDestroy(sim);
    return true;
}

/* A host file for (slot, gen) with one record per seq in [first, last],
 * step 2. Each record's thinkMs is its seq; the even ones carry a pool. */
static bool tbrHostFile(const char *path, uint8_t slot, uint16_t gen,
                        uint32_t first, uint32_t last) {
    HostRecWriter w;
    HostRecHeader hdr;
    BrainRecBuf b;
    uint32_t s;
    bool ok = true;
    memset(&hdr, 0, sizeof(hdr));
    SDL_strlcpy(hdr.hostName, "testhost", sizeof(hdr.hostName));
    SDL_strlcpy(hdr.block, "2026-11-04_120000", sizeof(hdr.block));
    hdr.slot = slot;
    hdr.placeGen = gen;
    if (!hostRecWriterOpen(&w, path, &hdr, "{\"cats\":[\"host\"]}")) {
        return false;
    }
    brainRecBufInit(&b);
    for (s = first; ok && s <= last; s += 2) {
        brainRecBufReset(&b);
        (void)brainRecBodyEncode(&b, (float)s, NULL, NULL, NULL,
                                 (s % 4u) == 0 ? "{\"pool\":1}" : NULL);
        ok = !b.failed && hostRecWriterAppend(&w, s, 1000u + s / 2u, b.data,
                                              b.len);
    }
    brainRecBufFree(&b);
    hostRecWriterClose(&w);
    return ok;
}

/* Reading a merged file back. */
typedef struct {
    BrainRecIn   *f;
    BrainRecBuf  *buf;
} TbrCap;

static size_t tbrCapRead(void *ctx, void *dst, size_t len) {
    TbrCap *c = (TbrCap *)ctx;
    size_t total = 0;
    while (total < len) {
        size_t got = brainRecInRead(c->f, (uint8_t *)dst + total, len - total);
        if (got == 0) break;
        total += got;
    }
    if (total > 0) brainRecBufPut(c->buf, dst, total);
    return total;
}

static bool tbrCapSkip(void *ctx, size_t len) {
    TbrCap *c = (TbrCap *)ctx;
    uint8_t tmp[4096];
    while (len > 0) {
        size_t n = len < sizeof(tmp) ? len : sizeof(tmp);
        if (!hostRecReadExact(c->f, tmp, n)) return false;
        brainRecBufPut(c->buf, tmp, n);
        len -= n;
    }
    return true;
}

typedef struct {
    int      frames;
    /* Per frame, per bot (at most 4 bots): slot, hosted, thinkMs, pool. */
    uint8_t  slot[64][4];
    bool     hosted[64][4];
    float    thinkMs[64][4];
    uint32_t poolLen[64][4];
    int      bots[64];
} TbrOut;

/* Walk path with the frame walker (what BrainTest's loader and the
 * splitter use) and pull out each bot's entry. */
static bool tbrRead(const char *path, TbrOut *o) {
    BrainRecBuf buf;
    TbrCap c;
    BrainRecReader r;
    bool ok = true;
    memset(o, 0, sizeof(*o));
    c.f = brainRecInOpen(path);
    if (c.f == NULL) return false;
    /* Every file here, the merged one too, is in the zstd container. */
    if (brainRecInFormat(c.f) != BRAINREC_FMT_ZSTD) {
        brainRecInClose(c.f);
        return false;
    }
    brainRecBufInit(&buf);
    c.buf = &buf;
    memset(&r, 0, sizeof(r));
    r.ctx = &c;
    r.read = tbrCapRead;
    r.skip = tbrCapSkip;
    if (brainRecWalkPreamble(&r, NULL, NULL) != BRAINREC_WALK_OK) {
        ok = false;
    }
    while (ok) {
        BrainRecFrameInfo fi;
        BrainRecWalkStatus ws;
        size_t pos;
        int b;
        brainRecBufReset(&buf);
        ws = brainRecWalkFrame(&r, &fi);
        if (ws == BRAINREC_WALK_EOF) break;
        if (ws != BRAINREC_WALK_OK || o->frames >= 64 || fi.botCount > 4) {
            ok = false;
            break;
        }
        /* The same steps as brainRecWalkFrame: magic, tick, the four
         * snapshot lists, the map track, then the bots. */
        pos = 4 + 4;
        pos += 1 + (size_t)buf.data[pos] * sizeof(TankSnapshot);
        pos += 1 + (size_t)buf.data[pos] * sizeof(ShellSnapshot);
        pos += 1 + (size_t)buf.data[pos] * sizeof(BaseSnapshot);
        pos += 1 + (size_t)buf.data[pos] * sizeof(PillSnapshot);
        if (buf.data[pos++] != 0) {
            pos += (size_t)MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
        } else {
            uint32_t nd;
            memcpy(&nd, buf.data + pos, 4);
            pos += 4 + (size_t)nd * 5;
        }
        if (pos >= buf.len) {
            ok = false;
            break;
        }
        o->bots[o->frames] = buf.data[pos++];
        for (b = 0; b < o->bots[o->frames]; b++) {
            size_t bl;
            uint32_t pl;
            o->slot[o->frames][b] = buf.data[pos++];
            bl = brainRecBodyMeasure(buf.data + pos, buf.len - pos);
            if (bl < 8) { ok = false; break; }
            o->hosted[o->frames][b] =
                brainRecBodyIsHosted(buf.data + pos, bl, NULL, NULL, NULL);
            memcpy(&o->thinkMs[o->frames][b], buf.data + pos, 4);
            memcpy(&pl, buf.data + pos + bl - 4, 4);
            /* the pool JSON is the tail: its length sits before it */
            o->poolLen[o->frames][b] = 0;
            if (bl >= 4) {
                size_t k;
                /* Walk back: find a u32 L at bl-4-L that equals L. */
                for (k = 0; k + 4 <= bl && k <= 64; k++) {
                    uint32_t cand;
                    memcpy(&cand, buf.data + pos + bl - 4 - k, 4);
                    if (cand == (uint32_t)k) {
                        o->poolLen[o->frames][b] = cand;
                        break;
                    }
                }
            }
            (void)pl;
            pos += bl;
        }
        o->frames++;
    }
    brainRecInClose(c.f);
    brainRecBufFree(&buf);
    return ok;
}

/* ================================================================
 * Host records fill the hosted markers by input sequence.
 * ================================================================ */
static void tbrPlanByTick(int frame, TbrBot *bots, int n) {
    (void)n;
    bots[1].hosted = true;
    bots[1].gen = 5;
    bots[1].lpi = 10u + 2u * (uint32_t)frame;
}

int run_brainrec_host_merge_by_tick(void) {
    static const uint8_t slots[2] = {0, 1};
    char dir[1024], btr[1100], hbr[1024], out[1024];
    const char *files[1];
    BrainRecMergeStats st;
    static TbrOut in, o;
    char err[256];
    int i;

    UT_ASSERT(utScratchPath(dir, sizeof(dir), "sess"));
    UT_ASSERT(utScratchPath(hbr, sizeof(hbr), "bot1_g5.hbr"));
    UT_ASSERT(utScratchPath(out, sizeof(out), "merged.btr"));
    snprintf(btr, sizeof(btr), "%s/%s", dir, BRAINREC_FILENAME);

    /* 20 frames: slot 0 runs on the server, slot 1 on the host (gen 5).
     * The server took input 10, 12, ... 48 by these frames. */
    UT_ASSERT(tbrRecord(dir, slots, 2, 20, tbrPlanByTick));
    UT_ASSERT(tbrRead(btr, &in));
    UT_ASSERT(in.frames == 20);
    /* The host thought from input 12 on (its first think came one think
     * after the server's first marker) and stopped at 44: the last two
     * frames lag by 2 and 4, inside the stale window. */
    UT_ASSERT(tbrHostFile(hbr, 1, 5, 12, 44));

    files[0] = hbr;
    err[0] = '\0';
    UT_ASSERT_MSG(brainRecMergeFiles(btr, files, 1, out, NULL, &st, err, sizeof(err)),
                  "merge failed: %s", err);
    UT_ASSERT(st.frames == 20);
    UT_ASSERT(st.markers == 20);
    UT_ASSERT(st.hostFiles == 1);
    UT_ASSERT_MSG(st.missing == 0, "missing %u", (unsigned)st.missing);
    UT_ASSERT_MSG(st.filled == 18 && st.stale == 2, "filled %u stale %u",
                  (unsigned)st.filled, (unsigned)st.stale);

    UT_ASSERT(tbrRead(out, &o));
    UT_ASSERT(o.frames == 20);
    for (i = 0; i < 20; i++) {
        uint32_t lpi = 10u + 2u * (uint32_t)i;
        float want = (float)(lpi < 12u ? 12u : (lpi > 44u ? 44u : lpi));
        UT_ASSERT(o.bots[i] == 2 && in.bots[i] == 2);
        UT_ASSERT(o.slot[i][0] == 0 && !o.hosted[i][0] && !in.hosted[i][0]);
        UT_ASSERT(o.thinkMs[i][0] == in.thinkMs[i][0]);
        UT_ASSERT(in.hosted[i][1]);
        UT_ASSERT(o.slot[i][1] == 1);
        UT_ASSERT_MSG(!o.hosted[i][1], "frame %d still a marker", i);
        UT_ASSERT_MSG(o.thinkMs[i][1] == want, "frame %d: %f, want %f", i,
                      (double)o.thinkMs[i][1], (double)want);
    }
    /* A record used twice keeps its pool only once. Frame 0 used record
     * 12 (pool), frame 1 used it again: no pool. */
    UT_ASSERT(o.poolLen[0][1] > 0);
    UT_ASSERT(o.poolLen[1][1] == 0);
    return 0;
}

/* ================================================================
 * A bot that moves between the host and the server inside one block,
 * and is placed on the host twice (two gens).
 * ================================================================ */
static void tbrPlanMidBlock(int i, TbrBot *bots, int n) {
    (void)n;
    if ((i >= 5 && i < 10) || i >= 15) {
        bots[0].hosted = true;
        bots[0].gen = (uint16_t)(i < 10 ? 5 : 9);
        bots[0].lpi = 2u + 2u * (uint32_t)(i < 10 ? i - 5 : i - 15);
    }
}

int run_brainrec_host_merge_mid_block_move(void) {
    static const uint8_t slots[1] = {2};
    char dir[1024], btr[1100], h5[1024], h9[1024], out[1024];
    const char *files[2];
    BrainRecMergeStats st;
    static TbrOut in, o;
    char err[256];
    int i;

    UT_ASSERT(utScratchPath(dir, sizeof(dir), "sess"));
    UT_ASSERT(utScratchPath(h5, sizeof(h5), "bot2_g5.hbr"));
    UT_ASSERT(utScratchPath(h9, sizeof(h9), "bot2_g9.hbr"));
    UT_ASSERT(utScratchPath(out, sizeof(out), "merged.btr"));
    snprintf(btr, sizeof(btr), "%s/%s", dir, BRAINREC_FILENAME);

    /* Frames 0-4: slot 2 on the server. 5-9: on the host, gen 5 (its
     * input sequence starts again from 2). 10-14: back on the server.
     * 15-19: on the host again, gen 9, a new connection from 2. */
    UT_ASSERT(tbrRecord(dir, slots, 1, 20, tbrPlanMidBlock));
    UT_ASSERT(tbrRead(btr, &in));
    UT_ASSERT(in.frames == 20);
    UT_ASSERT(tbrHostFile(h5, 2, 5, 2, 10));
    UT_ASSERT(tbrHostFile(h9, 2, 9, 2, 10));

    /* The order of the files does not matter: gen picks the file. */
    files[0] = h9;
    files[1] = h5;
    UT_ASSERT_MSG(brainRecMergeFiles(btr, files, 2, out, NULL, &st, err, sizeof(err)),
                  "merge failed: %s", err);
    UT_ASSERT(st.markers == 10);
    UT_ASSERT(st.hostFiles == 2);
    UT_ASSERT_MSG(st.filled == 10 && st.missing == 0, "filled %u missing %u",
                  (unsigned)st.filled, (unsigned)st.missing);
    UT_ASSERT(tbrRead(out, &o));
    UT_ASSERT(o.frames == 20);
    for (i = 0; i < 20; i++) {
        UT_ASSERT(o.bots[i] == 1 && o.slot[i][0] == 2);
        UT_ASSERT(!o.hosted[i][0]);
        if ((i >= 5 && i < 10) || i >= 15) {
            float want = (float)(2 + 2 * (i < 10 ? i - 5 : i - 15));
            UT_ASSERT_MSG(o.thinkMs[i][0] == want, "frame %d: %f want %f", i,
                          (double)o.thinkMs[i][0], (double)want);
            UT_ASSERT(in.hosted[i][0]);
        } else {
            UT_ASSERT(!in.hosted[i][0]);
            UT_ASSERT(o.thinkMs[i][0] == in.thinkMs[i][0]);
        }
    }
    return 0;
}

/* ================================================================
 * Andrew's first game with a Bot Host (Nov 4): the host was on another
 * BRAINREC_VERSION than the server, and the merge read none of its files.
 * Two bots on the host (gen 1: assigned in the lobby, built again before
 * the round, no new gen), one on the server. Slot 0's brain is built
 * again inside the block, so its records are in two parts.
 * ================================================================ */

/* tbrHostFile, with the header's brainrecVersion set to ver. */
static bool tbrHostFileV(const char *path, uint8_t slot, uint16_t gen,
                         uint32_t first, uint32_t last, uint32_t ver) {
    HostRecWriter w;
    HostRecHeader hdr;
    BrainRecBuf b;
    const char *legend = "{\"cats\":[\"host\"]}";
    uint32_t ll = (uint32_t)strlen(legend);
    uint32_t s;
    bool ok;
    BrainRecOut *f = brainRecOutOpen(path);
    if (f == NULL) return false;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, HOSTREC_MAGIC, sizeof(HOSTREC_MAGIC));
    hdr.version = HOSTREC_VERSION;
    hdr.brainrecVersion = ver;
    SDL_strlcpy(hdr.hostName, "testhost", sizeof(hdr.hostName));
    SDL_strlcpy(hdr.block, "2026-11-04_212558", sizeof(hdr.block));
    hdr.slot = slot;
    hdr.placeGen = gen;
    ok = tbrWrite(f, &hdr, sizeof(hdr)) && tbrWrite(f, &ll, 4) &&
         tbrWrite(f, legend, ll);
    memset(&w, 0, sizeof(w));
    w.file = f;
    brainRecBufInit(&b);
    for (s = first; ok && s <= last; s += 2) {
        brainRecBufReset(&b);
        (void)brainRecBodyEncode(&b, (float)s, NULL, NULL, NULL,
                                 (s % 4u) == 0 ? "{\"pool\":1}" : NULL);
        ok = !b.failed && hostRecWriterAppend(&w, s, 1000u + s / 2u, b.data,
                                              b.len);
    }
    brainRecBufFree(&b);
    hostRecWriterClose(&w);
    return ok;
}

static void tbrPlanOtherVersion(int i, TbrBot *bots, int n) {
    int k;
    (void)n;
    for (k = 0; k < 2; k++) {
        bots[k].hosted = true;
        bots[k].gen = 1;
        bots[k].lpi = 2u * (uint32_t)i;
    }
}

int run_brainrec_host_merge_other_version_rebuilt_brain(void) {
    static const uint8_t slots[3] = {0, 1, 2};
    char dir[1024], btr[1100];
    char h0a[1024], h0b[1024], h0bad[1024], h1[1024], out[1024];
    char name[64];
    const char *files[4];
    BrainRecMergeStats st;
    static TbrOut in, o;
    char err[256];
    int i;

    /* The part names the host writes when a brain is built again. */
    hostRecPartFileName(name, sizeof(name), 0, 1, 0);
    UT_ASSERT_MSG(strcmp(name, "bot0_g1.hbr") == 0, "part 0: %s", name);
    hostRecPartFileName(name, sizeof(name), 0, 1, 1);
    UT_ASSERT_MSG(strcmp(name, "bot0_g1_p1.hbr") == 0, "part 1: %s", name);
    hostRecFileName(name, sizeof(name), 0, 1);
    UT_ASSERT(strcmp(name, "bot0_g1.hbr") == 0);

    UT_ASSERT(utScratchPath(dir, sizeof(dir), "sess"));
    UT_ASSERT(utScratchPath(h0a, sizeof(h0a), "bot0_g1.hbr"));
    UT_ASSERT(utScratchPath(h0b, sizeof(h0b), "bot0_g1_p1.hbr"));
    UT_ASSERT(utScratchPath(h0bad, sizeof(h0bad), "bot0_g1_p2.hbr"));
    UT_ASSERT(utScratchPath(h1, sizeof(h1), "bot1_g1.hbr"));
    UT_ASSERT(utScratchPath(out, sizeof(out), "merged.btr"));
    snprintf(btr, sizeof(btr), "%s/%s", dir, BRAINREC_FILENAME);

    /* 20 frames. Slots 0 and 1 are hosted markers of gen 1 whose last
     * input goes 0, 2, ... 38; slot 2 runs on the server. */
    UT_ASSERT(tbrRecord(dir, slots, 3, 20, tbrPlanOtherVersion));
    UT_ASSERT(tbrRead(btr, &in));
    UT_ASSERT(in.frames == 20);

    /* Slot 0: an older brainrec version than the server's. Its brain is
     * built again after input 18; the new part starts at 22. Slot 1: a
     * newer version. A file below BRAINREC_VERSION_MIN_READ is skipped. */
    UT_ASSERT(tbrHostFileV(h0a, 0, 1, 0, 18, BRAINREC_VERSION - 1u));
    UT_ASSERT(tbrHostFileV(h0b, 0, 1, 22, 38, BRAINREC_VERSION - 1u));
    UT_ASSERT(tbrHostFileV(h1, 1, 1, 0, 38, BRAINREC_VERSION + 1u));
    UT_ASSERT(tbrHostFileV(h0bad, 0, 1, 0, 38, BRAINREC_VERSION_MIN_READ - 1u));

    /* The new part first: the order of the files does not matter. */
    files[0] = h0b;
    files[1] = h1;
    files[2] = h0bad;
    files[3] = h0a;
    err[0] = '\0';
    UT_ASSERT_MSG(brainRecMergeFiles(btr, files, 4, out, NULL, &st, err, sizeof(err)),
                  "merge failed: %s", err);
    UT_ASSERT(st.frames == 20);
    UT_ASSERT(st.markers == 40);
    UT_ASSERT_MSG(st.hostFiles == 3 && st.hostFilesSkipped == 1,
                  "used %u skipped %u", (unsigned)st.hostFiles,
                  (unsigned)st.hostFilesSkipped);
    UT_ASSERT_MSG(st.filled == 40 && st.stale == 0 && st.missing == 0,
                  "filled %u stale %u missing %u", (unsigned)st.filled,
                  (unsigned)st.stale, (unsigned)st.missing);

    UT_ASSERT(tbrRead(out, &o));
    UT_ASSERT(o.frames == 20);
    for (i = 0; i < 20; i++) {
        uint32_t lpi = 2u * (uint32_t)i;
        /* Input 20 has no record on slot 0: the new part's first record
         * (22) is one think ahead and fills it. */
        float want0 = (float)(lpi == 20u ? 22u : lpi);
        UT_ASSERT(o.bots[i] == 3);
        UT_ASSERT(o.slot[i][0] == 0 && o.slot[i][1] == 1 && o.slot[i][2] == 2);
        UT_ASSERT_MSG(!o.hosted[i][0] && !o.hosted[i][1],
                      "frame %d still a marker", i);
        UT_ASSERT_MSG(o.thinkMs[i][0] == want0, "frame %d slot 0: %f want %f",
                      i, (double)o.thinkMs[i][0], (double)want0);
        UT_ASSERT_MSG(o.thinkMs[i][1] == (float)lpi, "frame %d slot 1: %f", i,
                      (double)o.thinkMs[i][1]);
        UT_ASSERT(in.hosted[i][0] && in.hosted[i][1] && !in.hosted[i][2]);
        UT_ASSERT(!o.hosted[i][2] && o.thinkMs[i][2] == in.thinkMs[i][2]);
        /* The pool JSON of the host comes through (every second record
         * has one). */
        if ((lpi % 4u) == 0) {
            UT_ASSERT_MSG(o.poolLen[i][1] > 0, "frame %d slot 1: no pool", i);
            if (lpi != 20u) {
                UT_ASSERT_MSG(o.poolLen[i][0] > 0, "frame %d slot 0: no pool",
                              i);
            }
        }
    }
    return 0;
}

/* ================================================================
 * No host data: the markers stay and the file still walks.
 * ================================================================ */
static void tbrPlanMissing(int i, TbrBot *bots, int n) {
    (void)n;
    bots[0].hosted = true;
    bots[0].gen = 6;
    bots[0].lpi = 20u + 2u * (uint32_t)i;
}

int run_brainrec_host_merge_missing_block(void) {
    static const uint8_t slots[2] = {3, 4};
    char dir[1024], btr[1100], hWrong[1024], out[1024];
    const char *files[2];
    BrainRecMergeStats st;
    static TbrOut in, o;
    char err[256];
    int i;

    UT_ASSERT(utScratchPath(dir, sizeof(dir), "sess"));
    UT_ASSERT(utScratchPath(hWrong, sizeof(hWrong), "bot3_g4.hbr"));
    UT_ASSERT(utScratchPath(out, sizeof(out), "merged.btr"));
    snprintf(btr, sizeof(btr), "%s/%s", dir, BRAINREC_FILENAME);

    UT_ASSERT(tbrRecord(dir, slots, 2, 6, tbrPlanMissing));
    UT_ASSERT(tbrRead(btr, &in));
    UT_ASSERT(in.frames == 6);

    /* No files at all. */
    UT_ASSERT_MSG(brainRecMergeFiles(btr, NULL, 0, out, NULL, &st, err, sizeof(err)),
                  "merge failed: %s", err);
    UT_ASSERT(st.markers == 6 && st.missing == 6 && st.filled == 0);
    UT_ASSERT(tbrRead(out, &o));
    UT_ASSERT(o.frames == 6);
    for (i = 0; i < 6; i++) {
        UT_ASSERT(o.bots[i] == 2 && o.slot[i][0] == 3 && o.slot[i][1] == 4);
        UT_ASSERT(o.hosted[i][0]);
        UT_ASSERT(!in.hosted[i][1]);
        UT_ASSERT(!o.hosted[i][1] && o.thinkMs[i][1] == in.thinkMs[i][1]);
    }

    /* A file of another placement (gen 4) and one that is not a host
     * file: neither fills gen 6. */
    UT_ASSERT(tbrHostFile(hWrong, 3, 4, 20, 40));
    files[0] = hWrong;
    files[1] = btr;   /* not an .hbr: skipped */
    UT_ASSERT_MSG(brainRecMergeFiles(btr, files, 2, out, NULL, &st, err, sizeof(err)),
                  "merge failed: %s", err);
    UT_ASSERT(st.hostFiles == 1);
    UT_ASSERT(st.missing == 6 && st.filled == 0 && st.stale == 0);

    /* A record too far behind the marker does not fill it. */
    UT_ASSERT(tbrHostFile(hWrong, 3, 6, 2, 2));
    files[0] = hWrong;
    UT_ASSERT_MSG(brainRecMergeFiles(btr, files, 1, out, NULL, &st, err, sizeof(err)),
                  "merge failed: %s", err);
    UT_ASSERT_MSG(st.missing == 6, "missing %u", (unsigned)st.missing);
    return 0;
}

/* ================================================================
 * A host's gzipped print2 log that has the name of the server's plain one
 * is merged by tick into the server's file, which stays plain.
 * ================================================================ */
static bool tbrWriteText(const char *path, const char *text, bool gz) {
    size_t n = strlen(text);
    if (gz) {
        gzFile g = gzopen(path, "wb6");
        bool ok;
        if (g == NULL) return false;
        ok = gzwrite(g, text, (unsigned)n) == (int)n;
        return gzclose(g) == Z_OK && ok;
    } else {
        FILE *f = fopen(path, "wb");
        bool ok;
        if (f == NULL) return false;
        ok = fwrite(text, 1, n, f) == n;
        return fclose(f) == 0 && ok;
    }
}

/* The same reader the merge uses: plain, gzip or zstd. */
static bool tbrReadText(const char *path, char *out, size_t sz) {
    BrainRecIn *in = brainRecInOpen(path);
    size_t n;
    bool err;
    if (in == NULL) return false;
    n = brainRecInRead(in, out, sz - 1);
    err = brainRecInError(in);
    brainRecInClose(in);
    if (err) return false;
    out[n] = '\0';
    return true;
}

static bool tbrWriteZst(const char *path, const char *text) {
    BrainLogOut *o = brainLogOutOpen(path, BRAINLOG_ZSTD, strlen(text));
    bool ok;
    if (o == NULL) return false;
    ok = brainLogOutWrite(o, text, strlen(text));
    return brainLogOutClose(o) && ok;
}

static BrainRecFormat tbrFormatOf(const char *path) {
    unsigned char head[4] = {0};
    size_t n;
    FILE *f = fopen(path, "rb");
    if (f == NULL) return BRAINREC_FMT_NONE;
    n = fread(head, 1, sizeof head, f);
    fclose(f);
    return brainRecDetectFormat(head, n);
}

/* ================================================================
 * The print2 log store: a zstd log reads back, through the merge's
 * reader, to the same text, in a long log too. A host's .log.zst that
 * clashes with the server's .log.zst is merged by tick and stays zstd.
 * ================================================================ */
int run_brainrec_print2_zst_round_trip(void) {
    char sess[1024], host[1024], a[1100], b[1100], c[1100], text[512];
    SDL_PathInfo pi;

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "zsess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "zhost"));
    UT_ASSERT(SDL_CreateDirectory(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    UT_ASSERT(brainLogFormatOfName("x.log.zst") == BRAINLOG_ZSTD);
    UT_ASSERT(brainLogFormatOfName("x.log.gz") == BRAINLOG_GZIP);
    UT_ASSERT(brainLogFormatOfName("x.log") == BRAINLOG_PLAIN);

    /* A long log (2 MB, lines over 64 KB apart) reads back byte for byte. */
    {
        size_t cap = 2u << 20, len = 0, got;
        char *big = (char *)malloc(cap), *back = (char *)malloc(cap + 16);
        BrainLogOut *o;
        BrainRecIn *in;
        int t = 0;
        UT_ASSERT(big != NULL && back != NULL);
        while (len + 64 < cap) {
            len += (size_t)snprintf(big + len, cap - len,
                                    "===TICK %d===\nline %d %d\n", t, t * 7, t % 13);
            t++;
        }
        snprintf(c, sizeof(c), "%s/big.log.zst", sess);
        o = brainLogOutOpen(c, BRAINLOG_ZSTD, len);
        UT_ASSERT(o != NULL);
        UT_ASSERT(brainLogOutWrite(o, big, len / 3));
        UT_ASSERT(brainLogOutWrite(o, big + len / 3, len - len / 3));
        UT_ASSERT(brainLogOutClose(o));
        UT_ASSERT(tbrFormatOf(c) == BRAINREC_FMT_ZSTD);
        UT_ASSERT(SDL_GetPathInfo(c, &pi) && pi.size > 0 && (size_t)pi.size < len / 10);
        in = brainRecInOpen(c);
        UT_ASSERT(in != NULL);
        got = brainRecInRead(in, back, cap + 16);
        UT_ASSERT(!brainRecInError(in) && !brainRecInTruncated(in));
        brainRecInClose(in);
        UT_ASSERT_MSG(got == len, "read %u of %u", (unsigned)got, (unsigned)len);
        UT_ASSERT(memcmp(big, back, len) == 0);
        free(big);
        free(back);
        (void)SDL_RemovePath(c);
    }

    /* The clash: both zstd; merged by tick, kept zstd, raw copy kept. */
    snprintf(a, sizeof(a), "%s/print2_bot1.log.zst", sess);
    snprintf(b, sizeof(b), "%s/print2_bot1.log.zst", host);
    UT_ASSERT(tbrWriteZst(a, "head s\n===TICK 10===\ns10\n===TICK 30===\ns30\n"));
    UT_ASSERT(tbrWriteZst(b, "===TICK 20===\nh20\n===TICK 40===\nh40\n"));
    /* A host .zst clashing with the server's older .gz form. */
    snprintf(c, sizeof(c), "%s/print2_bot2.log.gz", sess);
    UT_ASSERT(tbrWriteText(c, "===TICK 1===\ns1\n", true));
    snprintf(c, sizeof(c), "%s/print2_bot2.log.zst", host);
    UT_ASSERT(tbrWriteZst(c, "===TICK 2===\nh2\n"));

    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, NULL, NULL, NULL));

    UT_ASSERT(tbrFormatOf(a) == BRAINREC_FMT_ZSTD);
    UT_ASSERT(tbrReadText(a, text, sizeof(text)));
    UT_ASSERT(strcmp(text, "head s\n===TICK 10===\ns10\n===TICK 20===\nh20\n"
                           "===TICK 30===\ns30\n===TICK 40===\nh40\n") == 0);
    snprintf(b, sizeof(b), "%s/%s/h_print2_bot1.log.zst", sess, BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrReadText(b, text, sizeof(text)));
    UT_ASSERT(strcmp(text, "===TICK 20===\nh20\n===TICK 40===\nh40\n") == 0);
    /* The .gz server file takes the .zst host log in, and stays gzip. */
    snprintf(c, sizeof(c), "%s/print2_bot2.log.gz", sess);
    UT_ASSERT(tbrReadText(c, text, sizeof(text)));
    UT_ASSERT(strcmp(text, "===TICK 1===\ns1\n===TICK 2===\nh2\n") == 0);
    snprintf(c, sizeof(c), "%s/print2_bot2.log.zst", sess);
    UT_ASSERT(!SDL_GetPathInfo(c, &pi));
    UT_ASSERT(!SDL_GetPathInfo(host, &pi));
    return 0;
}

/* ================================================================
 * The print2 merge reads a line of at most BRAINREC_PRINT2_LINE_MAX
 * bytes. A longer host line (zstd or gzip, with or without a line end)
 * stops that merge with no output file; a long line under the limit
 * still merges.
 * ================================================================ */
int run_brainrec_print2_line_cap(void) {
    char dir[1024], a[1100], b[1100], out[1100];
    const size_t over = (size_t)BRAINREC_PRINT2_LINE_MAX + 16;
    const char *head = "===TICK 2===\n";
    size_t headLen = strlen(head);
    char *big = (char *)malloc(over + 2);
    SDL_PathInfo pi;
    int pass;

    UT_ASSERT(big != NULL);
    UT_ASSERT(utScratchPath(dir, sizeof(dir), "p2cap"));
    UT_ASSERT(SDL_CreateDirectory(dir));
    snprintf(a, sizeof(a), "%s/print2_bot1.log", dir);
    snprintf(out, sizeof(out), "%s/merged.log", dir);
    UT_ASSERT(tbrWriteText(a, "===TICK 1===\ns1\n===TICK 3===\ns3\n", false));

    /* pass 0: zstd, no line end; 1: gzip, no line end; 2: gzip with a
     * line end. */
    for (pass = 0; pass < 3; pass++) {
        size_t n = over;
        memcpy(big, head, headLen);
        memset(big + headLen, 'x', n - headLen);
        if (pass == 2) big[n++] = '\n';
        big[n] = '\0';
        snprintf(b, sizeof(b), "%s/host%d.log%s", dir, pass,
                 pass == 0 ? ".zst" : ".gz");
        UT_ASSERT(pass == 0 ? tbrWriteZst(b, big) : tbrWriteText(b, big, true));
        UT_ASSERT_MSG(!brainRecMergePrint2(a, b, out, BRAINLOG_PLAIN),
                      "pass %d: a line over the limit merged", pass);
        UT_ASSERT_MSG(!SDL_GetPathInfo(out, &pi),
                      "pass %d: the output file was kept", pass);
        (void)SDL_RemovePath(b);
    }

    /* A 1 MB line (under the limit) merges in tick order. */
    {
        const size_t longLen = 1u << 20;
        char text[64];
        BrainRecIn *in;
        size_t got;
        char *back = (char *)malloc(longLen + 256);
        UT_ASSERT(back != NULL);
        memcpy(big, head, headLen);
        memset(big + headLen, 'y', longLen);
        big[headLen + longLen] = '\n';
        big[headLen + longLen + 1] = '\0';
        snprintf(b, sizeof(b), "%s/hostlong.log.zst", dir);
        UT_ASSERT(tbrWriteZst(b, big));
        UT_ASSERT(brainRecMergePrint2(a, b, out, BRAINLOG_PLAIN));
        in = brainRecInOpen(out);
        UT_ASSERT(in != NULL);
        got = brainRecInRead(in, back, longLen + 256);
        UT_ASSERT(!brainRecInError(in));
        brainRecInClose(in);
        UT_ASSERT_MSG(got == 16 + headLen + longLen + 1 + 16,
                      "merged %u bytes", (unsigned)got);
        UT_ASSERT(memcmp(back, "===TICK 1===\ns1\n", 16) == 0);
        UT_ASSERT(memcmp(back + 16, big, headLen + longLen + 1) == 0);
        memcpy(text, back + 16 + headLen + longLen + 1, 16);
        text[16] = '\0';
        UT_ASSERT(strcmp(text, "===TICK 3===\ns3\n") == 0);
        free(back);
    }
    free(big);
    return 0;
}

int run_brainrec_host_print2_gz(void) {
    char sess[1024], host[1024], a[1100], b[1100], other[1100], text[512];
    SDL_PathInfo pi;

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "p2sess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "p2host"));
    UT_ASSERT(SDL_CreateDirectory(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(a, sizeof(a), "%s/print2_bot1.log", sess);
    snprintf(b, sizeof(b), "%s/print2_bot1.log.gz", host);
    snprintf(other, sizeof(other), "%s/print2_bot0.log.gz", host);
    UT_ASSERT(tbrWriteText(a, "head s\n===TICK 10===\ns10\n===TICK 30===\ns30\n", false));
    UT_ASSERT(tbrWriteText(b, "===TICK 20===\nh20\n===TICK 40===\nh40\n", true));
    UT_ASSERT(tbrWriteText(other, "===TICK 5===\nh5\n", true));

    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, NULL, NULL, NULL));

    /* The clash: one plain file, the ticks in order, no copy beside it. */
    UT_ASSERT(tbrReadText(a, text, sizeof(text)));
    UT_ASSERT(strcmp(text, "head s\n===TICK 10===\ns10\n===TICK 20===\nh20\n"
                           "===TICK 30===\ns30\n===TICK 40===\nh40\n") == 0);
    snprintf(b, sizeof(b), "%s/print2_bot1.log.gz", sess);
    UT_ASSERT(!SDL_GetPathInfo(b, &pi));
    snprintf(b, sizeof(b), "%s/bothost_h_print2_bot1.log.gz", sess);
    UT_ASSERT(!SDL_GetPathInfo(b, &pi));
    /* No clash: the .gz file moves in as it is. */
    snprintf(other, sizeof(other), "%s/print2_bot0.log.gz", sess);
    UT_ASSERT(tbrReadText(other, text, sizeof(text)));
    UT_ASSERT(strcmp(text, "===TICK 5===\nh5\n") == 0);
    /* The host's copy of the merged log is kept as it came. */
    snprintf(b, sizeof(b), "%s/%s/h_print2_bot1.log.gz", sess,
             BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrReadText(b, text, sizeof(text)));
    UT_ASSERT(strcmp(text, "===TICK 20===\nh20\n===TICK 40===\nh40\n") == 0);
    /* The host folder is gone after a full merge. */
    UT_ASSERT(!SDL_GetPathInfo(host, &pi));
    return 0;
}

/* ================================================================
 * The folder lock: a log compression of a folder waits while a merge
 * holds it, and a merge waits while a compression holds it.
 * ================================================================ */
typedef struct {
    const char   *dir;
    SDL_AtomicInt started;
    int           count;
} TbrGz;

static int SDLCALL tbrGzThread(void *arg) {
    TbrGz *g = (TbrGz *)arg;
    SDL_SetAtomicInt(&g->started, 1);
    g->count = brainRecordCompressLogsNow(g->dir);
    return 0;
}

static bool tbrExists(const char *path) {
    SDL_PathInfo pi;
    return SDL_GetPathInfo(path, &pi);
}

int run_brainrec_dir_lock_orders_merge_and_gzip(void) {
    char sess[1024], other[1024], plain[1100], gz[1100];
    TbrGz g;
    SDL_Thread *th;
    int i;

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "lockblock"));
    UT_ASSERT(utScratchPath(other, sizeof(other), "lockother"));
    UT_ASSERT(SDL_CreateDirectory(sess));
    UT_ASSERT(SDL_CreateDirectory(other));
    snprintf(plain, sizeof(plain), "%s/print2_bot0.log", sess);
    snprintf(gz, sizeof(gz), "%s/print2_bot0.log.zst", sess);
    (void)SDL_RemovePath(gz);
    UT_ASSERT(tbrWriteText(plain, "===TICK 1===\nx\n", false));

    /* A merge holds the folder (by another spelling of its path). */
    {
        char alias[1100];
        snprintf(alias, sizeof(alias), "%s/../lockblock/", sess);
        UT_ASSERT(brainRecordDirLock(alias));
    }
    /* Another folder is not held up. */
    UT_ASSERT(brainRecordCompressLogsNow(other) == 0);

    memset(&g, 0, sizeof(g));
    g.dir = sess;
    g.count = -1;
    th = SDL_CreateThread(tbrGzThread, "tbr_gz", &g);
    UT_ASSERT(th != NULL);
    for (i = 0; i < 200 && SDL_GetAtomicInt(&g.started) == 0; i++) SDL_Delay(5);
    SDL_Delay(300);
    /* The compression waits: the plain log is still there, no .zst. */
    UT_ASSERT(g.count == -1);
    UT_ASSERT(tbrExists(plain));
    UT_ASSERT(!tbrExists(gz));
    brainRecordDirUnlock(sess);
    SDL_WaitThread(th, NULL);
    UT_ASSERT(g.count == 1);
    UT_ASSERT(!tbrExists(plain));
    UT_ASSERT(tbrExists(gz));

    /* Pending: a block left for the next one to open is compressed by the
     * recorder, so a merge leaves it alone. */
    UT_ASSERT(!brainRecordLogCompressPending(sess));
    brainRecordDeferLogCompress(sess);
    UT_ASSERT(brainRecordLogCompressPending("debug_sessions/lockblock"));
    brainRecordFinishLogCompress();
    UT_ASSERT(!brainRecordLogCompressPending(sess));
    return 0;
}

/* ================================================================
 * A relative --cachedir becomes a full path.
 * ================================================================ */
int run_brainrec_host_make_absolute(void) {
    char p[512];
    char *cwd;

    SDL_strlcpy(p, "D:\\a\\.\\b\\..\\c\\", sizeof(p));
    UT_ASSERT(brainRecMakeAbsolute(p, sizeof(p)));
    UT_ASSERT(strcmp(p, "D:/a/c") == 0);
    SDL_strlcpy(p, "/x/y/..", sizeof(p));
    UT_ASSERT(brainRecMakeAbsolute(p, sizeof(p)));
    UT_ASSERT(strcmp(p, "/x") == 0);
    SDL_strlcpy(p, "/..", sizeof(p));
    UT_ASSERT(brainRecMakeAbsolute(p, sizeof(p)));
    UT_ASSERT(strcmp(p, "/") == 0);

    SDL_strlcpy(p, "./rec/cache", sizeof(p));
    UT_ASSERT(brainRecMakeAbsolute(p, sizeof(p)));
    cwd = SDL_GetCurrentDirectory();
    UT_ASSERT(cwd != NULL);
    {
        char want[512];
        char *c;
        SDL_snprintf(want, sizeof(want), "%srec/cache", cwd);
        for (c = want; *c != '\0'; c++) {
            if (*c == '\\') *c = '/';
        }
        SDL_free(cwd);
        UT_ASSERT(strcmp(p, want) == 0);
    }
    UT_ASSERT(!brainRecMakeAbsolute(p, 4));
    return 0;
}

/* ================================================================
 * Names and paths a peer sends, and the delete that cleardebug and a sent
 * block use.
 * ================================================================ */
int run_brainrec_host_path_checks(void) {
    char root[1024], sub[1024], file[1024], out[64];
    uint64_t bytes = 0;
    uint32_t files = 0;
    FILE *fp;

    /* Names. */
    UT_ASSERT(brainRecNameOk("2026-11-04_120000", false));
    UT_ASSERT(brainRecNameOk("bot3_g12.hbr", true));
    UT_ASSERT(!brainRecNameOk("bot3_g12.hbr", false));
    UT_ASSERT(!brainRecNameOk("", true));
    UT_ASSERT(!brainRecNameOk(".", true));
    UT_ASSERT(!brainRecNameOk("..", true));
    UT_ASSERT(!brainRecNameOk(".hidden", true));
    UT_ASSERT(!brainRecNameOk("a/b", true));
    UT_ASSERT(!brainRecNameOk("a\\b", true));
    UT_ASSERT(!brainRecNameOk("C:", true));
    UT_ASSERT(!brainRecNameOk("a b", true));

    brainRecSafeName("127.0.0.1:27650", out, sizeof(out), true);
    UT_ASSERT_MSG(strcmp(out, "127.0.0.1_27650") == 0, "got %s", out);
    UT_ASSERT(brainRecNameOk(out, true));
    brainRecSafeName("..", out, sizeof(out), true);
    UT_ASSERT(brainRecNameOk(out, true));
    brainRecSafeName("", out, sizeof(out), false);
    UT_ASSERT(brainRecNameOk(out, false));
    brainRecSafeName("andrew-bsmt/../x", out, sizeof(out), false);
    UT_ASSERT(brainRecNameOk(out, false));

    /* Paths. */
    UT_ASSERT(brainRecPathUnder("D:/c/recordings", "D:/c/recordings/a"));
    UT_ASSERT(brainRecPathUnder("D:/c/recordings", "D:/c/recordings/a/b.hbr"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c/recordings"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c/recordings/"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c/recordingsX/a"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c/recordings/../x"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c/recordings/a/../../x"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c/recordings/./a"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c/recordings//a"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "D:/c"));
    UT_ASSERT(!brainRecPathUnder("D:/c/recordings", "E:/c/recordings/a"));

    /* The delete keeps to its root. */
    UT_ASSERT(utScratchPath(root, sizeof(root), "recordings"));
    UT_ASSERT(SDL_CreateDirectory(root));
    SDL_snprintf(sub, sizeof(sub), "%s/srv/blk", root);
    UT_ASSERT(SDL_CreateDirectory(sub));
    SDL_snprintf(file, sizeof(file), "%s/bot1_g2.hbr", sub);
    fp = fopen(file, "wb");
    UT_ASSERT(fp != NULL);
    fwrite("12345", 1, 5, fp);
    fclose(fp);

    /* Outside the root, or the root itself: refused, nothing deleted. */
    UT_ASSERT(!brainRecRemoveTree(sub, root, &bytes, &files));
    UT_ASSERT(!brainRecRemoveTree(root, root, &bytes, &files));
    {
        char up[1100];
        SDL_snprintf(up, sizeof(up), "%s/srv/../srv", root);
        UT_ASSERT(!brainRecRemoveTree(root, up, &bytes, &files));
    }
    {
        SDL_PathInfo pi;
        UT_ASSERT(SDL_GetPathInfo(file, &pi) && pi.type == SDL_PATHTYPE_FILE);
    }
    /* Inside: deleted, with the bytes counted. */
    {
        char srv[1100];
        SDL_snprintf(srv, sizeof(srv), "%s/srv", root);
        bytes = 0;
        files = 0;
        UT_ASSERT(brainRecRemoveTree(root, srv, &bytes, &files));
        UT_ASSERT_MSG(bytes == 5 && files == 1, "bytes %llu files %u",
                      (unsigned long long)bytes, (unsigned)files);
        UT_ASSERT(!SDL_GetPathInfo(srv, NULL));
        /* Gone already: true, nothing deleted. */
        UT_ASSERT(brainRecRemoveTree(root, srv, &bytes, &files));
        UT_ASSERT(bytes == 0 && files == 0);
    }
    return 0;
}

/* ================================================================
 * CTRL_BOT_HOST_REC and the recording fields of CTRL_BOT_HOST_STATUS.
 * ================================================================ */
int run_brainrec_host_rec_codec(void) {
    ControlEvent in, out;
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t len = 0;
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_BOT_HOST_REC);
    ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_BOT_HOST_REC);

    UT_ASSERT(enc != NULL && dec != NULL);
    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_HOST_REC;
    in.u.botHostRec.op = BOT_HOST_REC_OP_STATE;
    in.u.botHostRec.flags = BOT_HOST_REC_F_LOWDISK;
    in.u.botHostRec.state = BOT_HOST_REC_STATE_UPLOADING;
    in.u.botHostRec.percent = 42;
    in.u.botHostRec.botsDone = 1;
    in.u.botHostRec.botsTotal = 2;
    in.u.botHostRec.a = 0x01020304u;
    in.u.botHostRec.b = 0xA0B0C0D0u;
    SDL_strlcpy(in.u.botHostRec.block, "2026-11-04_120000",
                sizeof(in.u.botHostRec.block));
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    memset(&out, 0, sizeof(out));
    UT_ASSERT(dec(buf, len, &out));
    UT_ASSERT(out.u.botHostRec.op == BOT_HOST_REC_OP_STATE);
    UT_ASSERT(out.u.botHostRec.flags == BOT_HOST_REC_F_LOWDISK);
    UT_ASSERT(out.u.botHostRec.state == BOT_HOST_REC_STATE_UPLOADING);
    UT_ASSERT(out.u.botHostRec.percent == 42);
    UT_ASSERT(out.u.botHostRec.botsDone == 1);
    UT_ASSERT(out.u.botHostRec.botsTotal == 2);
    UT_ASSERT(out.u.botHostRec.a == 0x01020304u);
    UT_ASSERT(out.u.botHostRec.b == 0xA0B0C0D0u);
    UT_ASSERT(strcmp(out.u.botHostRec.block, "2026-11-04_120000") == 0);
    UT_ASSERT(!dec(buf, len - 1, &out));

    /* A block name that is not one path part is refused. */
    SDL_strlcpy(in.u.botHostRec.block, "../x", sizeof(in.u.botHostRec.block));
    if (enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK) {
        UT_ASSERT(!dec(buf, len, &out));
    }

    /* The lobby row: progress and bot counts. */
    enc = transportControlCodecBodyEncoder(CTRL_BOT_HOST_STATUS);
    dec = transportControlCodecBodyDecoder(CTRL_BOT_HOST_STATUS);
    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_HOST_STATUS;
    in.u.botHostStatus.idx = 1;
    in.u.botHostStatus.connected = 1;
    in.u.botHostStatus.state = BOT_HOST_SYNC_READY;
    in.u.botHostStatus.used = 2;
    in.u.botHostStatus.slots = 2;
    in.u.botHostStatus.seats = (uint16_t)((1u << 2) | (1u << 5));
    in.u.botHostStatus.recState = BOT_HOST_REC_STATE_UPLOADING;
    in.u.botHostStatus.recPercent = 42;
    in.u.botHostStatus.recBotsDone = 1;
    in.u.botHostStatus.recBots = 2;
    SDL_strlcpy(in.u.botHostStatus.name, "andrew-bsmt",
                sizeof(in.u.botHostStatus.name));
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT(dec(buf, len, &out));
    UT_ASSERT(out.u.botHostStatus.recState == BOT_HOST_REC_STATE_UPLOADING);
    UT_ASSERT(out.u.botHostStatus.recPercent == 42);
    UT_ASSERT(out.u.botHostStatus.recBotsDone == 1);
    UT_ASSERT(out.u.botHostStatus.recBots == 2);
    /* More bots done than to send is refused. */
    in.u.botHostStatus.recBotsDone = 3;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT(!dec(buf, len, &out));
    return 0;
}

/* ================================================================
 * The server keeps every file a host uploaded, as it came, in
 * <session>/bothost_raw/, and answers MERGED only when every host file
 * was read and filled entries.
 * ================================================================ */

static void tbrPlanSession(int i, TbrBot *bots, int n) {
    (void)n;
    bots[1].hosted = true;
    bots[1].gen = 5;
    bots[1].lpi = 20u + 2u * (uint32_t)i;
}

/* A session folder whose brainrec.btr has 6 frames: slot 0 local, slot 1
 * hosted (gen 5, inputs 20 to 30). */
static bool tbrSession(const char *dir) {
    static const uint8_t slots[2] = {0, 1};
    return tbrRecord(dir, slots, 2, 6, tbrPlanSession);
}

int run_brainrec_host_merge_dir_keeps_raw(void) {
    char sess[1024], host[1024], p[1200];
    BrainRecMergeStats st;
    HostRecReader r;
    TbrOut o;
    int i;

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "rawsess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "rawhost"));
    UT_ASSERT(tbrSession(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g5.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 5, 20, 30));
    snprintf(p, sizeof(p), "%s/print2_bot1.log", sess);
    UT_ASSERT(tbrWriteText(p, "===TICK 10===\ns10\n", false));
    snprintf(p, sizeof(p), "%s/print2_bot1.log.gz", host);
    UT_ASSERT(tbrWriteText(p, "===TICK 20===\nh20\n", true));

    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL));
    UT_ASSERT_MSG(st.missing == 0 && st.hostFiles == 1, "missing %u files %u",
                  (unsigned)st.missing, (unsigned)st.hostFiles);
    UT_ASSERT(st.hostFilesUnused == 0 && st.btrMissing == 0);
    UT_ASSERT(brainRecMergeVerdict(true, &st) == BOT_HOST_REC_FAIL_NONE);

    /* The merge used the host file ... */
    snprintf(p, sizeof(p), "%s/%s", sess, BRAINREC_FILENAME);
    UT_ASSERT(tbrRead(p, &o));
    UT_ASSERT(o.frames == 6);
    for (i = 0; i < 6; i++) {
        UT_ASSERT(o.bots[i] == 2 && o.slot[i][1] == 1 && !o.hosted[i][1]);
    }
    /* ... and kept it as it came, with the host's print2 log. */
    snprintf(p, sizeof(p), "%s/%s/h_bot1_g5.hbr", sess, BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(hostRecReaderOpen(&r, p));
    UT_ASSERT(r.hdr.slot == 1 && r.hdr.placeGen == 5);
    hostRecReaderClose(&r);
    snprintf(p, sizeof(p), "%s/%s/h_print2_bot1.log.gz", sess,
             BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrExists(p));
    /* Not beside the session's files, and the staging folder is gone. */
    snprintf(p, sizeof(p), "%s/bothost_h_bot1_g5.hbr", sess);
    UT_ASSERT(!tbrExists(p));
    UT_ASSERT(!tbrExists(host));
    return 0;
}

int run_brainrec_host_merge_verdict(void) {
    char sess[1024], host[1024], p[1200];
    BrainRecMergeStats st;
    uint8_t r;

    /* A host file this server cannot read: UNREADABLE, still kept. */
    UT_ASSERT(utScratchPath(sess, sizeof(sess), "vsessA"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "vhostA"));
    UT_ASSERT(tbrSession(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g5.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 5, 20, 30));
    snprintf(p, sizeof(p), "%s/bot2_g1.hbr", host);
    UT_ASSERT(tbrHostFileV(p, 2, 1, 20, 30, BRAINREC_VERSION_MIN_READ - 1u));
    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL));
    UT_ASSERT(st.hostFilesSkipped == 1);
    r = brainRecMergeVerdict(true, &st);
    UT_ASSERT_MSG(r == BOT_HOST_REC_FAIL_UNREADABLE, "reason %u", (unsigned)r);
    snprintf(p, sizeof(p), "%s/%s/h_bot2_g1.hbr", sess, BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrExists(p));

    /* A host file of another placement fills nothing: NO_FILL. */
    UT_ASSERT(utScratchPath(sess, sizeof(sess), "vsessB"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "vhostB"));
    UT_ASSERT(tbrSession(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g4.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 4, 20, 30));
    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL));
    UT_ASSERT(st.hostFiles == 1 && st.hostFilesUnused == 1);
    UT_ASSERT(st.missing == 6);
    r = brainRecMergeVerdict(true, &st);
    UT_ASSERT_MSG(r == BOT_HOST_REC_FAIL_NO_FILL, "reason %u", (unsigned)r);
    snprintf(p, sizeof(p), "%s/%s/h_bot1_g4.hbr", sess, BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrExists(p));

    /* A session with no brainrec.btr: NO_BTR, the host file kept. */
    UT_ASSERT(utScratchPath(sess, sizeof(sess), "vsessC"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "vhostC"));
    UT_ASSERT(SDL_CreateDirectory(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g5.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 5, 20, 30));
    (void)brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL);
    UT_ASSERT(st.btrMissing == 1);
    r = brainRecMergeVerdict(true, &st);
    UT_ASSERT_MSG(r == BOT_HOST_REC_FAIL_NO_BTR, "reason %u", (unsigned)r);
    snprintf(p, sizeof(p), "%s/%s/h_bot1_g5.hbr", sess, BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrExists(p));

    /* A merge that stopped is never MERGED. */
    memset(&st, 0, sizeof(st));
    UT_ASSERT(brainRecMergeVerdict(true, &st) == BOT_HOST_REC_FAIL_NONE);
    UT_ASSERT(brainRecMergeVerdict(false, &st) == BOT_HOST_REC_FAIL_MERGE);
    UT_ASSERT(brainRecMergeVerdict(true, NULL) == BOT_HOST_REC_FAIL_MERGE);
    /* Each reason has its own text. */
    for (r = BOT_HOST_REC_FAIL_NONE; r <= BOT_HOST_REC_FAIL_NO_FILL; r++) {
        const char *t = brainRecMergeFailText(r);
        UT_ASSERT(t != NULL && t[0] != '\0');
        UT_ASSERT(strcmp(t, "unknown reason") != 0);
    }
    UT_ASSERT(strcmp(brainRecMergeFailText(99), "unknown reason") == 0);
    return 0;
}

/* Frames in path, by the shared walker; -1 if it cannot be read. */
static int tbrCountFrames(const char *path) {
    BrainRecIn *g = brainRecInOpen(path);
    BrainRecReader r;
    BrainRecFrameInfo fi;
    BrainRecWalkStatus ws;
    int n = 0;
    if (g == NULL) return -1;
    brainRecWalkReaderFromIn(&r, g);
    if (brainRecWalkPreamble(&r, NULL, NULL) != BRAINREC_WALK_OK) {
        brainRecInClose(g);
        return -1;
    }
    for (;;) {
        ws = brainRecWalkFrame(&r, &fi);
        if (ws == BRAINREC_WALK_EOF) break;
        if (ws != BRAINREC_WALK_OK) {
            n = -1;
            break;
        }
        n++;
    }
    brainRecInClose(g);
    return n;
}

/* The Lenovo case (session 20261114_001428): a host sends a block the
 * server merged before (it never got that ACK). The second merge finds no
 * entry left for its files: NO_FILL. Sending it again would give the same
 * answer each time, so the ACK is MERGED and the host stops. Every other
 * failure is still FAILED. */
int run_brainrec_host_merge_again_acks_merged(void) {
    char sess[1024], host[1024], p[1200];
    BrainRecMergeStats st;
    uint8_t r;

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "againsess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "againhost"));
    UT_ASSERT(tbrSession(sess));

    /* First upload: it fills every entry. */
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g5.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 5, 20, 30));
    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL));
    UT_ASSERT_MSG(st.markers == 6 && st.filled + st.stale == 6,
                  "markers %u filled %u stale %u", (unsigned)st.markers,
                  (unsigned)st.filled, (unsigned)st.stale);
    r = brainRecMergeVerdict(true, &st);
    UT_ASSERT(r == BOT_HOST_REC_FAIL_NONE);
    UT_ASSERT(brainRecMergeAckState(r) == BOT_HOST_REC_ACK_MERGED);

    /* The same file again: nothing is left to fill. */
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g5.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 5, 20, 30));
    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL));
    UT_ASSERT_MSG(st.markers == 0 && st.filled == 0 && st.hostFiles == 1 &&
                  st.hostFilesUnused == 1, "markers %u filled %u files %u "
                  "unused %u", (unsigned)st.markers, (unsigned)st.filled,
                  (unsigned)st.hostFiles, (unsigned)st.hostFilesUnused);
    r = brainRecMergeVerdict(true, &st);
    UT_ASSERT_MSG(r == BOT_HOST_REC_FAIL_NO_FILL, "reason %u", (unsigned)r);
    UT_ASSERT(brainRecMergeAckState(r) == BOT_HOST_REC_ACK_MERGED);
    /* Kept as it came. */
    snprintf(p, sizeof(p), "%s/%s/h_bot1_g5.hbr", sess, BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrExists(p));

    /* Every other reason makes the host send again. */
    for (r = BOT_HOST_REC_FAIL_BROKEN; r < BOT_HOST_REC_FAIL_NO_FILL; r++) {
        UT_ASSERT_MSG(brainRecMergeAckState(r) == BOT_HOST_REC_ACK_FAILED,
                      "reason %u", (unsigned)r);
    }
    UT_ASSERT(brainRecMergeAckState(99) == BOT_HOST_REC_ACK_FAILED);
    return 0;
}

typedef struct {
    FILE *f;
    Uint32 holdMs;
} TbrHold;

static int SDLCALL tbrHoldThread(void *data) {
    TbrHold *h = (TbrHold *)data;
    SDL_Delay(h->holdMs);
    fclose(h->f);
    return 0;
}

/* Another program holds brainrec.btr open for a moment when the merge
 * replaces it (BrainTest's load browser, a virus scanner). On Windows
 * the rename fails while the file is open; the merge waits and tries
 * again instead of "replace failed" (andrew-bsmt's first merge in session
 * 20261114_001428). */
int run_brainrec_host_merge_replace_waits(void) {
    char sess[1024], host[1024], p[1200], btr[1200];
    BrainRecMergeStats st;
    TbrHold hold;
    SDL_Thread *t;
    bool ok;
    int frames;

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "holdsess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "holdhost"));
    UT_ASSERT(tbrSession(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g5.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 5, 20, 30));

    snprintf(btr, sizeof(btr), "%s/%s", sess, BRAINREC_FILENAME);
    hold.f = fopen(btr, "rb");
    UT_ASSERT(hold.f != NULL);
    hold.holdMs = 1500u;
    t = SDL_CreateThread(tbrHoldThread, "tbr_hold", &hold);
    UT_ASSERT(t != NULL);
    ok = brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL);
    SDL_WaitThread(t, NULL);
    UT_ASSERT(ok);
    UT_ASSERT(brainRecMergeVerdict(ok, &st) == BOT_HOST_REC_FAIL_NONE);
    UT_ASSERT_MSG(st.markers == 6 && st.filled == 6 && st.missing == 0,
                  "markers %u filled %u missing %u", (unsigned)st.markers,
                  (unsigned)st.filled, (unsigned)st.missing);
    frames = tbrCountFrames(btr);
    UT_ASSERT_MSG(frames == 6, "the merged file has %d frames", frames);
    /* No copy is left beside it. */
    snprintf(p, sizeof(p), "%s.merge.tmp", btr);
    UT_ASSERT(!tbrExists(p));
    snprintf(p, sizeof(p), "%s.bak", btr);
    UT_ASSERT(!tbrExists(p));
    return 0;
}

/* A host that joins again while its upload is merged gets the ACK on its
 * new connection (the Lenovo's upload folder went from _2 to _3, and its
 * MERGED answer was lost). Only the same name, kind and address count, and
 * a new connection that sends the block again now waits for its own. */
int run_brainrec_host_ack_target_rejoined(void) {
    static BotHostConn saved[3];
    static const char *block = "ut652_ack_block";
    BotHostConn *a = &udpServer.botHosts[0];
    BotHostConn *b = &udpServer.botHosts[1];
    BotHostConn *c = &udpServer.botHosts[2];
    const uint32_t ip = 0x2400A8C0u;   /* 192.168.0.36, as stored */
    int same, rejoined, otherIp, otherName, sending, gone;

    saved[0] = *a; saved[1] = *b; saved[2] = *c;
    memset(a, 0, sizeof(*a));
    memset(b, 0, sizeof(*b));
    memset(c, 0, sizeof(*c));
    SDL_strlcpy(a->name, "andrew-lenovo", sizeof(a->name));
    a->connected = true;
    a->connId = 11;
    {
        struct in_addr v4;
        v4.s_addr = ip;
        boloAddrFromV4(v4, 0, &a->addr);
    }

    /* Still the same connection. */
    same = serverBotRecAckTarget(0, 11, false, ip, "andrew-lenovo", block);

    /* It went and joined again on slot 1. */
    a->connected = false;
    *b = *a;
    b->connected = true;
    b->connId = 12;
    /* Another host of another name on slot 2 is never chosen. */
    SDL_strlcpy(c->name, "andrew-bsmt", sizeof(c->name));
    c->connected = true;
    c->connId = 13;
    {
        struct in_addr v4;
        v4.s_addr = ip;
        boloAddrFromV4(v4, 0, &c->addr);
    }
    rejoined = serverBotRecAckTarget(0, 11, false, ip, "andrew-lenovo", block);
    otherName = serverBotRecAckTarget(0, 11, false, ip, "andrew-laptop", block);
    otherIp = serverBotRecAckTarget(0, 11, false, ip + 1u, "andrew-lenovo",
                                    block);
    /* The new connection sends the block again now: no ACK for it. */
    b->recState = BOT_HOST_REC_STATE_UPLOADING;
    sending = serverBotRecAckTarget(0, 11, false, ip, "andrew-lenovo", block);
    b->recState = 0;
    /* Gone and not back. */
    b->connected = false;
    gone = serverBotRecAckTarget(0, 11, false, ip, "andrew-lenovo", block);

    *a = saved[0]; *b = saved[1]; *c = saved[2];
    UT_ASSERT_MSG(same == 0, "same %d", same);
    UT_ASSERT_MSG(rejoined == 1, "rejoined %d", rejoined);
    UT_ASSERT_MSG(otherName == -1, "other name %d", otherName);
    UT_ASSERT_MSG(otherIp == -1, "other ip %d", otherIp);
    UT_ASSERT_MSG(sending == -1, "sending %d", sending);
    UT_ASSERT_MSG(gone == -1, "gone %d", gone);
    return 0;
}

/* A slot legend from an uploaded file that is not a closed object (no '}')
 * leaves the global legend as it was; a good one still goes in. */
int run_brainrec_host_legend_unclosed(void) {
    char *r;

    r = brainRecLegendAddSlot("{}", 2, "{\"a\":1");
    UT_ASSERT(r != NULL);
    UT_ASSERT_MSG(strcmp(r, "{}") == 0, "got %s", r);
    free(r);

    r = brainRecLegendAddSlot("{\"x\":1}", 2, "{");
    UT_ASSERT(r != NULL);
    UT_ASSERT_MSG(strcmp(r, "{\"x\":1}") == 0, "got %s", r);
    free(r);

    /* A global legend with no closing '}' is kept as it is. */
    r = brainRecLegendAddSlot("{\"x\":1", 2, "{\"a\":1}");
    UT_ASSERT(r != NULL);
    UT_ASSERT_MSG(strcmp(r, "{\"x\":1") == 0, "got %s", r);
    free(r);

    r = brainRecLegendAddSlot("{}", 2, "{\"a\":1}");
    UT_ASSERT(r != NULL);
    UT_ASSERT_MSG(strcmp(r, "{\"a\":1,\"slots\":{\"2\":{\"a\":1}}}") == 0, "got %s", r);
    free(r);
    return 0;
}

/* A host's recording piece for a block this server has no finished
 * session folder for writes nothing: no staging folder beside it, no
 * file, no bytes counted. Its DONE is answered NO_SESSION. */
int run_brainrec_host_upload_no_session(void) {
    static BotHostConn saved;
    BotHostConn *hc = &udpServer.botHosts[0];
    BulkStreamHeader hd;
    uint8_t data[16];
    bool noSession, wrote;
    uint64_t bytes;

    saved = *hc;
    memset(hc, 0, sizeof(*hc));
    SDL_strlcpy(hc->name, "ut652host", sizeof(hc->name));

    memset(&hd, 0, sizeof(hd));
    memset(data, 0x5A, sizeof(data));
    hd.kind = BULK_KIND_REC_CHUNK;
    hd.gen = sizeof(data);
    hd.totalSize = sizeof(data);
    SDL_strlcpy(hd.path, "ut652_no_such_block/bot1_g1.hbr/0", sizeof(hd.path));
    hd.pathLen = (uint8_t)strlen(hd.path);
    serverBotRecPiece(0, &hd, data);

    noSession = hc->recNoSession;
    wrote = hc->recFile != NULL || hc->recStage[0] != '\0';
    bytes = hc->recBytes;
    if (hc->recFile != NULL) fclose(hc->recFile);
    *hc = saved;

    UT_ASSERT(noSession);
    UT_ASSERT(!wrote);
    UT_ASSERT(bytes == 0);
    UT_ASSERT(!tbrExists("debug_sessions/ut652_no_such_block_bothost_ut652host"));
    UT_ASSERT(!tbrExists("debug_sessions/ut652_no_such_block"));
    return 0;
}

/* An uploaded file that is not a .hbr and not a print2_bot log is not
 * taken into the session folder: a brainrec.btr the session lacks stays
 * out, as does any other name. Each is kept as a raw copy in bothost_raw/
 * instead. The print2_bot logs still move in, and the staging folder is
 * gone after the merge. */
int run_brainrec_host_merge_dir_other_names(void) {
    char sess[1024], host[1024], p[1200];
    BrainRecMergeStats st;

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "othersess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "otherhost"));
    UT_ASSERT(SDL_CreateDirectory(sess));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/print2_bot2.log", host);
    UT_ASSERT(tbrWriteText(p, "===TICK 7===\nh7\n", false));
    snprintf(p, sizeof(p), "%s/print2_bot3.log.gz", host);
    UT_ASSERT(tbrWriteText(p, "===TICK 8===\nh8\n", true));
    snprintf(p, sizeof(p), "%s/%s", host, BRAINREC_FILENAME);
    UT_ASSERT(tbrWriteText(p, "not a recording\n", false));
    snprintf(p, sizeof(p), "%s/optimize.log", host);
    UT_ASSERT(tbrWriteText(p, "x\n", false));
    snprintf(p, sizeof(p), "%s/print2_bot4.txt", host);
    UT_ASSERT(tbrWriteText(p, "x\n", false));

    UT_ASSERT(brainRecMergeDir(sess, host, "h", NULL, &st, NULL, NULL));

    snprintf(p, sizeof(p), "%s/print2_bot2.log", sess);
    UT_ASSERT(tbrExists(p));
    snprintf(p, sizeof(p), "%s/print2_bot3.log.gz", sess);
    UT_ASSERT(tbrExists(p));
    snprintf(p, sizeof(p), "%s/%s", sess, BRAINREC_FILENAME);
    UT_ASSERT(!tbrExists(p));
    snprintf(p, sizeof(p), "%s/bothost_h_%s", sess, BRAINREC_FILENAME);
    UT_ASSERT(!tbrExists(p));
    snprintf(p, sizeof(p), "%s/optimize.log", sess);
    UT_ASSERT(!tbrExists(p));
    snprintf(p, sizeof(p), "%s/print2_bot4.txt", sess);
    UT_ASSERT(!tbrExists(p));
    /* Each is kept as it came, by the host's name, in bothost_raw/. */
    snprintf(p, sizeof(p), "%s/%s/h_%s", sess, BRAINREC_HOST_RAW_DIR,
             BRAINREC_FILENAME);
    UT_ASSERT(tbrExists(p));
    snprintf(p, sizeof(p), "%s/%s/h_optimize.log", sess, BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrExists(p));
    snprintf(p, sizeof(p), "%s/%s/h_print2_bot4.txt", sess,
             BRAINREC_HOST_RAW_DIR);
    UT_ASSERT(tbrExists(p));
    UT_ASSERT(!tbrExists(host));
    return 0;
}

/* The size of a file in bytes, 0 when it is not there. */
static uint64_t tbrFileBytes(const char *path) {
    SDL_PathInfo pi;
    if (!SDL_GetPathInfo(path, &pi) || pi.type != SDL_PATHTYPE_FILE) return 0;
    return (uint64_t)pi.size;
}

/* Set the free disk space the server keeps to what one upload test needs:
 * the bytes the test sends, twice (the staged copy, then the merged or raw
 * copy). With the server's own floor of 50 GiB these tests failed on a
 * machine with less free than that. Returns the floor to put back. */
static uint64_t tbrFloorFor(uint64_t sendBytes) {
    return serverBotRecSetDiskFloor(2u * sendBytes);
}

/* The upload's file cap counts a file when it opens. Pieces that each
 * open a new file and never finish it still count; at the cap the next
 * new file is refused and not made. */
int run_brainrec_host_upload_file_cap(void) {
    static BotHostConn saved;
    static const char *block = "ut652_cap_block";
    BotHostConn *hc = &udpServer.botHosts[0];
    BulkStreamHeader hd;
    char sess[256], stage[512], p[700];
    uint8_t data[4];
    uint32_t opened, finished, openedAtCap;
    bool bad, madeAtCap, sessMade;
    uint64_t floorWas;
    int i;

    snprintf(sess, sizeof(sess), "debug_sessions/%s", block);
    sessMade = SDL_CreateDirectory(sess);
    saved = *hc;
    memset(hc, 0, sizeof(*hc));
    SDL_strlcpy(hc->name, "ut652host", sizeof(hc->name));
    /* The server asked this host for the block (an OPEN). */
    serverBotRecNoteAsked(block, 0);
    memset(data, 0x5A, sizeof(data));
    /* Four pieces of sizeof(data) bytes are sent. */
    floorWas = tbrFloorFor(4u * sizeof(data));

    /* Three files, each 4 bytes long, each sent no further than byte 0. */
    for (i = 0; i < 3; i++) {
        memset(&hd, 0, sizeof(hd));
        hd.kind = BULK_KIND_REC_CHUNK;
        hd.gen = sizeof(data);
        hd.totalSize = 0;
        snprintf(hd.path, sizeof(hd.path), "%s/print2_bot%d.log/0", block, i);
        hd.pathLen = (uint8_t)strlen(hd.path);
        serverBotRecPiece(0, &hd, data);
    }
    opened = hc->recFilesOpened;
    finished = hc->recFiles;
    SDL_strlcpy(stage, hc->recStage, sizeof(stage));

    /* At the cap: the next new file is refused. */
    hc->recFilesOpened = 4096u;
    memset(&hd, 0, sizeof(hd));
    hd.kind = BULK_KIND_REC_CHUNK;
    hd.gen = sizeof(data);
    hd.totalSize = sizeof(data);
    snprintf(hd.path, sizeof(hd.path), "%s/print2_bot9.log/0", block);
    hd.pathLen = (uint8_t)strlen(hd.path);
    serverBotRecPiece(0, &hd, data);
    bad = hc->recBad;
    openedAtCap = hc->recFilesOpened;
    snprintf(p, sizeof(p), "%s/print2_bot9.log", stage);
    madeAtCap = tbrExists(p);

    if (hc->recFile != NULL) fclose(hc->recFile);
    *hc = saved;
    (void)serverBotRecSetDiskFloor(floorWas);
    for (i = 0; i < 10; i++) {
        snprintf(p, sizeof(p), "%s/print2_bot%d.log", stage, i);
        (void)SDL_RemovePath(p);
    }
    if (stage[0] != '\0') (void)SDL_RemovePath(stage);
    (void)SDL_RemovePath(sess);

    UT_ASSERT(sessMade);
    UT_ASSERT(stage[0] != '\0');
    UT_ASSERT_MSG(opened == 3, "opened %u", (unsigned)opened);
    UT_ASSERT_MSG(finished == 0, "finished %u", (unsigned)finished);
    UT_ASSERT(bad);
    UT_ASSERT(openedAtCap == 4096u);
    UT_ASSERT(!madeAtCap);
    return 0;
}

static int tbrRecOps(int h, uint8_t *ops, int max);
static int tbrRecOpCount(const uint8_t *ops, int n, uint8_t op);

static void tbrPlanFive(int i, TbrBot *bots, int n) {
    int k;
    for (k = 1; k < n; k++) {
        bots[k].hosted = true;
        bots[k].gen = 5;
        bots[k].lpi = 20u + 2u * (uint32_t)i;
    }
}

/* More host files than one merge holds open at once (64) do not make the
 * merge fail. Here 5 bots each have 14 files for the same place, 70 in
 * all, and every one is wanted at the first frame: 64 open, the other 6
 * wait until one reaches its end. No file counts as not readable, and
 * every entry is filled. Before, the files past the 64th were skipped and
 * the block failed each time it was sent. */
int run_brainrec_host_merge_many_files(void) {
    enum { BOTS = 5, PER = 14, N = BOTS * PER };
    static const uint8_t slots[1 + BOTS] = {0, 1, 2, 3, 4, 5};
    static char paths[N][1200];
    const char *list[N];
    char sess[1024], host[1024], btr[1200], out[1200];
    BrainRecMergeStats st;
    char err[256];
    int i;
    bool ok;

    UT_ASSERT(N > HOSTREC_MERGE_MAX_FILES);
    UT_ASSERT(utScratchPath(sess, sizeof(sess), "manysess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "manyhost"));
    UT_ASSERT(tbrRecord(sess, slots, 1 + BOTS, 6, tbrPlanFive));
    UT_ASSERT(SDL_CreateDirectory(host));
    for (i = 0; i < N; i++) {
        uint8_t slot = (uint8_t)(1 + i / PER);
        snprintf(paths[i], sizeof(paths[i]), "%s/bot%u_g5_p%d.hbr", host,
                 (unsigned)slot, i % PER);
        UT_ASSERT(tbrHostFile(paths[i], slot, 5, 20, 30));
        list[i] = paths[i];
    }

    snprintf(btr, sizeof(btr), "%s/%s", sess, BRAINREC_FILENAME);
    snprintf(out, sizeof(out), "%s/merged.tmp", sess);
    err[0] = '\0';
    ok = brainRecMergeFiles(btr, list, N, out, "testhost", &st, err,
                            sizeof(err));
    UT_ASSERT_MSG(ok, "merge failed: %s", err);
    UT_ASSERT_MSG(st.hostFiles == N && st.hostFilesSkipped == 0,
                  "files %u skipped %u", (unsigned)st.hostFiles,
                  (unsigned)st.hostFilesSkipped);
    UT_ASSERT_MSG(st.markers == 6 * BOTS && st.filled + st.stale == 6 * BOTS,
                  "markers %u filled %u stale %u", (unsigned)st.markers,
                  (unsigned)st.filled, (unsigned)st.stale);
    UT_ASSERT(brainRecMergeVerdict(ok, &st) != BOT_HOST_REC_FAIL_UNREADABLE);
    UT_ASSERT(tbrCountFrames(out) == 6);
    return 0;
}

/* A host fills only the entries the server marked with that host's name.
 * A host with no name (a player with none) is a name too: it does not fill
 * the entries of a named host. Before, an empty name filled every entry. */
int run_brainrec_host_merge_empty_name_is_a_name(void) {
    char sess[1024], host[1024], btr[1200], out[1200], p[1200];
    const char *list[1];
    BrainRecMergeStats st;
    char err[256];

    UT_ASSERT(utScratchPath(sess, sizeof(sess), "namesess"));
    UT_ASSERT(utScratchPath(host, sizeof(host), "namehost"));
    UT_ASSERT(tbrSession(sess));   /* its entries are marked "testhost" */
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p, sizeof(p), "%s/bot1_g5.hbr", host);
    UT_ASSERT(tbrHostFile(p, 1, 5, 20, 30));
    list[0] = p;
    snprintf(btr, sizeof(btr), "%s/%s", sess, BRAINREC_FILENAME);
    snprintf(out, sizeof(out), "%s/merged.tmp", sess);

    UT_ASSERT(brainRecMergeFiles(btr, list, 1, out, "", &st, err, sizeof(err)));
    UT_ASSERT_MSG(st.otherHost == 6 && st.filled + st.stale == 0,
                  "other %u filled %u stale %u", (unsigned)st.otherHost,
                  (unsigned)st.filled, (unsigned)st.stale);
    UT_ASSERT(brainRecMergeFiles(btr, list, 1, out, "otherhost", &st, err,
                                 sizeof(err)));
    UT_ASSERT(st.otherHost == 6 && st.filled + st.stale == 0);
    UT_ASSERT(brainRecMergeFiles(btr, list, 1, out, "testhost", &st, err,
                                 sizeof(err)));
    UT_ASSERT(st.otherHost == 0 && st.filled + st.stale == 6);
    return 0;
}

/* An upload refused for its size is answered when the piece is refused, so
 * the host stops sending; its staging folder is deleted; and the pieces
 * still on their way are dropped. A new upload of the block starts with an
 * empty staging folder. */
int run_brainrec_host_upload_refused_at_once(void) {
    static BotHostConn saved;
    static const char *block = "ut652_refuse_block";
    BotHostConn *hc = &udpServer.botHosts[0];
    BulkStreamHeader hd;
    char sess[256], stage[512], p[700];
    uint8_t data[4];
    uint8_t ops[64];
    bool sessMade, madeFirst, goneAfter, bad, early, madeLate, startedAgain;
    bool leftoverGone;
    int n, acks, acksLate;
    uint32_t tickWas = udpServer.tickCount;
    uint64_t floorWas;

    snprintf(sess, sizeof(sess), "debug_sessions/%s", block);
    sessMade = SDL_CreateDirectory(sess);
    saved = *hc;
    memset(hc, 0, sizeof(*hc));
    channelMuxInit(&hc->channelMux);
    SDL_strlcpy(hc->name, "ut652host", sizeof(hc->name));
    hc->connected = true;
    hc->connId = 22;
    serverBotRecNoteAsked(block, 0);
    memset(data, 0x5A, sizeof(data));
    /* Four pieces of sizeof(data) bytes are sent. */
    floorWas = tbrFloorFor(4u * sizeof(data));

    /* One file starts. */
    memset(&hd, 0, sizeof(hd));
    hd.kind = BULK_KIND_REC_CHUNK;
    hd.gen = sizeof(data);
    hd.totalSize = 0;
    snprintf(hd.path, sizeof(hd.path), "%s/print2_bot1.log/0", block);
    hd.pathLen = (uint8_t)strlen(hd.path);
    serverBotRecPiece(0, &hd, data);
    SDL_strlcpy(stage, hc->recStage, sizeof(stage));
    snprintf(p, sizeof(p), "%s/print2_bot1.log", stage);
    madeFirst = tbrExists(p);

    /* The file count is at its limit: the next new file is refused. */
    hc->recFilesOpened = 4096u;
    snprintf(hd.path, sizeof(hd.path), "%s/print2_bot2.log/0", block);
    hd.pathLen = (uint8_t)strlen(hd.path);
    hd.totalSize = sizeof(data);
    serverBotRecPiece(0, &hd, data);
    bad = hc->recBad;
    early = hc->recAckedEarly;
    goneAfter = stage[0] != '\0' && !tbrExists(stage);
    n = tbrRecOps(0, ops, 64);
    acks = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_ACK);

    /* A piece sent before the host read the answer: dropped, no new ACK. */
    snprintf(hd.path, sizeof(hd.path), "%s/print2_bot3.log/0", block);
    hd.pathLen = (uint8_t)strlen(hd.path);
    serverBotRecPiece(0, &hd, data);
    madeLate = tbrExists(stage);
    n = tbrRecOps(0, ops, 64);
    acksLate = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_ACK);

    /* Later the host sends the block again from its first byte. A file
     * left in the folder by anything before is not part of it. */
    (void)SDL_CreateDirectory(stage);
    snprintf(p, sizeof(p), "%s/print2_bot7.log", stage);
    (void)tbrWriteText(p, "left over\n", false);
    udpServer.tickCount += 1000u;
    snprintf(hd.path, sizeof(hd.path), "%s/print2_bot1.log/0", block);
    hd.pathLen = (uint8_t)strlen(hd.path);
    hd.totalSize = 0;
    serverBotRecPiece(0, &hd, data);
    startedAgain = !hc->recBad && hc->recFilesOpened == 1;
    leftoverGone = !tbrExists(p);

    if (hc->recFile != NULL) fclose(hc->recFile);
    udpServer.tickCount = tickWas;
    *hc = saved;
    (void)serverBotRecSetDiskFloor(floorWas);
    snprintf(p, sizeof(p), "%s/print2_bot1.log", stage);
    (void)SDL_RemovePath(p);
    if (stage[0] != '\0') (void)SDL_RemovePath(stage);
    (void)SDL_RemovePath(sess);

    UT_ASSERT(sessMade);
    UT_ASSERT(madeFirst);
    UT_ASSERT(bad);
    UT_ASSERT(early);
    UT_ASSERT(goneAfter);
    UT_ASSERT_MSG(acks == 1, "ACKs at the refusal %d", acks);
    UT_ASSERT(!madeLate);
    UT_ASSERT_MSG(acksLate == 1, "ACKs after a late piece %d", acksLate);
    UT_ASSERT(startedAgain);
    UT_ASSERT(leftoverGone);
    return 0;
}

/* With less free disk than the server keeps, the first piece of an upload
 * is refused: the host gets its answer at once and nothing is written.
 * The floor is set to more than any disk holds, so the result does not
 * depend on the machine. */
int run_brainrec_host_upload_refused_on_low_disk(void) {
    static BotHostConn saved;
    static const char *block = "ut_lowdisk_block";
    BotHostConn *hc = &udpServer.botHosts[0];
    BulkStreamHeader hd;
    char sess[256], stage[512], p[700];
    uint8_t data[4];
    uint8_t ops[64];
    bool sessMade, bad, early, madeFile;
    uint64_t floorWas;
    int n, acks;

    snprintf(sess, sizeof(sess), "debug_sessions/%s", block);
    (void)SDL_CreateDirectory("debug_sessions");
    sessMade = SDL_CreateDirectory(sess);
    saved = *hc;
    memset(hc, 0, sizeof(*hc));
    channelMuxInit(&hc->channelMux);
    SDL_strlcpy(hc->name, "utlowdisk", sizeof(hc->name));
    hc->connected = true;
    hc->connId = 31;
    serverBotRecNoteAsked(block, 0);
    memset(data, 0x5A, sizeof(data));
    floorWas = serverBotRecSetDiskFloor(UINT64_MAX);

    memset(&hd, 0, sizeof(hd));
    hd.kind = BULK_KIND_REC_CHUNK;
    hd.gen = sizeof(data);
    hd.totalSize = sizeof(data);
    snprintf(hd.path, sizeof(hd.path), "%s/print2_bot1.log/0", block);
    hd.pathLen = (uint8_t)strlen(hd.path);
    serverBotRecPiece(0, &hd, data);

    bad = hc->recBad;
    early = hc->recAckedEarly;
    SDL_strlcpy(stage, hc->recStage, sizeof(stage));
    snprintf(p, sizeof(p), "%s_bothost_utlowdisk/print2_bot1.log", sess);
    madeFile = tbrExists(p);
    n = tbrRecOps(0, ops, 64);
    acks = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_ACK);

    if (hc->recFile != NULL) fclose(hc->recFile);
    *hc = saved;
    (void)serverBotRecSetDiskFloor(floorWas);
    (void)SDL_RemovePath(p);
    if (stage[0] != '\0') (void)SDL_RemovePath(stage);
    (void)SDL_RemovePath(sess);

    UT_ASSERT(sessMade);
    UT_ASSERT(bad);
    UT_ASSERT(early);
    UT_ASSERT(!madeFile);
    UT_ASSERT_MSG(acks == 1, "ACKs at the refusal %d", acks);
    UT_ASSERT(floorWas == 50ull * 1024u * 1024u * 1024u);
    return 0;
}

/* Send one whole file of a block to the server as one upload piece.
 * Returns its size, 0 when it cannot be read. */
static uint32_t tbrUploadFile(const char *block, const char *name,
                              const char *path) {
    static uint8_t buf[256 * 1024];
    BulkStreamHeader hd;
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) return 0;
    n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (n == 0 || n == sizeof(buf)) return 0;
    memset(&hd, 0, sizeof(hd));
    hd.kind = BULK_KIND_REC_CHUNK;
    hd.gen = (uint32_t)n;        /* the whole file's size */
    hd.totalSize = (uint32_t)n;  /* this piece */
    snprintf(hd.path, sizeof(hd.path), "%s/%s/0", block, name);
    hd.pathLen = (uint8_t)strlen(hd.path);
    serverBotRecPiece(0, &hd, buf);
    return (uint32_t)n;
}

/* A whole upload through the server: the pieces, the DONE, the merge on
 * its thread and the ACK. The host sends a file for a bot the server put
 * on it, and one for a bot the server never put on it. The first fills its
 * entries; the second is kept as a raw copy under another name and is not
 * merged. Before, the merge took every file whose entries carried the
 * host's name, so a host could fill entries of another host that gave the
 * same name. */
int run_brainrec_host_upload_only_placed_bots(void) {
    static BotHostConn saved;
    static const char *block = "ut652_placed_block";
    BotHostConn *hc = &udpServer.botHosts[0];
    char sess[256], host[1024], p1[1200], p2[1200], btr[400], out[400];
    char raw[400];
    const char *list[1];
    ControlEvent evt;
    BrainRecMergeStats st;
    uint8_t ops[64];
    char err[256];
    uint32_t n1, n2;
    uint64_t floorWas;
    int i, acks = 0, rawCount = 0, notPlaced = 0;
    char **names;
    bool sessMade, merged;

    (void)SDL_CreateDirectory("debug_sessions");
    snprintf(sess, sizeof(sess), "debug_sessions/%s", block);
    (void)brainRecRemoveTree("debug_sessions", sess, NULL, NULL);
    sessMade = tbrSession(sess);   /* bot 1 hosted at place 5, "testhost" */
    UT_ASSERT(sessMade);
    UT_ASSERT(utScratchPath(host, sizeof(host), "placedhost"));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p1, sizeof(p1), "%s/bot1_g5.hbr", host);
    snprintf(p2, sizeof(p2), "%s/bot2_g9.hbr", host);
    UT_ASSERT(tbrHostFile(p1, 1, 5, 20, 30));
    UT_ASSERT(tbrHostFile(p2, 2, 9, 20, 30));

    saved = *hc;
    memset(hc, 0, sizeof(*hc));
    channelMuxInit(&hc->channelMux);
    SDL_strlcpy(hc->name, "testhost", sizeof(hc->name));
    hc->connected = true;
    hc->connId = 23;

    /* The block is open while the server puts bot 1 on the host. */
    transportUdpServerRecOpen(sess, 0);
    serverBotRecNoteAsked(block, 0);
    serverBotRecNotePlaced(0, 1, 5);
    transportUdpServerRecClose();

    /* Both host files are sent, and the merge writes the session's
     * recording again. */
    snprintf(btr, sizeof(btr), "%s/%s", sess, BRAINREC_FILENAME);
    floorWas = tbrFloorFor(tbrFileBytes(p1) + tbrFileBytes(p2) +
                           tbrFileBytes(btr));

    n1 = tbrUploadFile(block, "bot1_g5.hbr", p1);
    n2 = tbrUploadFile(block, "bot2_g9.hbr", p2);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_REC;
    evt.u.botHostRec.op = BOT_HOST_REC_OP_DONE;
    evt.u.botHostRec.a = 2;
    evt.u.botHostRec.b = n1 + n2;
    SDL_strlcpy(evt.u.botHostRec.block, block, sizeof(evt.u.botHostRec.block));
    serverBotRecOnControl(0, &evt);

    /* The merge runs on its own thread; the service takes its result. */
    for (i = 0; i < 500 && acks == 0; i++) {
        int n;
        serverBotRecService(NULL, true);
        n = tbrRecOps(0, ops, 64);
        acks = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_ACK);
        if (acks == 0) SDL_Delay(10);
    }
    *hc = saved;
    (void)serverBotRecSetDiskFloor(floorWas);

    snprintf(raw, sizeof(raw), "%s/%s", sess, BRAINREC_HOST_RAW_DIR);
    names = SDL_GlobDirectory(raw, "*", 0, &rawCount);
    for (i = 0; names != NULL && i < rawCount; i++) {
        if (strstr(names[i], "bot2_g9.hbr.notplaced") != NULL) notPlaced++;
    }
    SDL_free(names);

    /* Every entry of bot 1 was filled: a second merge of its file finds no
     * marker left. */
    snprintf(btr, sizeof(btr), "%s/%s", sess, BRAINREC_FILENAME);
    snprintf(out, sizeof(out), "%s/again.tmp", sess);
    list[0] = p1;
    err[0] = '\0';
    merged = brainRecMergeFiles(btr, list, 1, out, "testhost", &st, err,
                                sizeof(err));
    (void)brainRecRemoveTree("debug_sessions", sess, NULL, NULL);

    UT_ASSERT(n1 > 0 && n2 > 0);
    UT_ASSERT_MSG(acks == 1, "ACKs %d", acks);
    UT_ASSERT_MSG(rawCount == 2, "raw copies %d", rawCount);
    UT_ASSERT_MSG(notPlaced == 1, "not placed copies %d", notPlaced);
    UT_ASSERT_MSG(merged, "second merge: %s", err);
    UT_ASSERT_MSG(st.markers == 0, "markers left %u", (unsigned)st.markers);
    return 0;
}

/* The BOT_HOST_REC ops queued on host h's control channel, in order. */
static int tbrRecOps(int h, uint8_t *ops, int max) {
    const ChannelState *c = &udpServer.botHosts[h].channelMux.ch[CHANNEL_CONTROL];
    uint32_t seq;
    int n = 0;
    for (seq = c->ackedSeq; seq < c->nextSeq && n < max; seq++) {
        uint32_t idx = seq % c->window;
        const uint8_t *msg = c->sendData + (size_t)idx * c->segSize;
        if (c->sendLen[idx] > 3 && msg[0] == (uint8_t)CTRL_BOT_HOST_REC) {
            ops[n++] = msg[3];
        }
    }
    return n;
}

static int tbrRecOpCount(const uint8_t *ops, int n, uint8_t op) {
    int i, k = 0;
    for (i = 0; i < n; i++) {
        if (ops[i] == op) k++;
    }
    return k;
}

/* No upload while a game runs. The 15-minute block roll inside a game
 * asks no UPLOAD and starts no merge; game over asks it; each game start
 * says HOLD to stop an upload under way. */
int run_brainrec_host_upload_waits_for_game_end(void) {
    static BotHostConn saved;
    BotHostConn *hc = &udpServer.botHosts[0];
    uint8_t ops[64];
    int n, holdAtStart, uploadInRoll, openInRoll, uploadAtEnd, closeAtEnd;
    int holdNext;
    bool owedInGame, owedAfter, mergeKept, busyInGame;

    saved = *hc;
    memset(hc, 0, sizeof(*hc));
    channelMuxInit(&hc->channelMux);
    SDL_strlcpy(hc->name, "ut-hold-host", sizeof(hc->name));
    hc->connected = true;
    hc->connId = 21;

    /* The game starts: block 1 opens, and the host is told to HOLD. */
    transportUdpServerRecOpen("debug_sessions/ut652_hold_1", 0);
    serverBotRecOnGameStart();
    serverBotRecService(NULL, false);
    n = tbrRecOps(0, ops, 64);
    holdAtStart = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_HOLD);

    /* The 15-minute roll, inside the game: block 1 closes and block 2
     * opens. No UPLOAD goes out; the ask waits. A whole upload that came
     * in during the game is not merged. */
    transportUdpServerRecClose();
    transportUdpServerRecOpen("debug_sessions/ut652_hold_2", 45000);
    hc->recMergeWant = true;
    serverBotRecService(NULL, false);
    serverBotRecService(NULL, false);
    n = tbrRecOps(0, ops, 64);
    uploadInRoll = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_UPLOAD);
    openInRoll = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_OPEN);
    owedInGame = hc->recUploadOwed;
    mergeKept = hc->recMergeWant;
    busyInGame = serverBotRecBusy(0);
    hc->recMergeWant = false;   /* no real upload to merge here */

    /* Game over: block 2 closes and, between games, the UPLOAD goes. */
    transportUdpServerRecClose();
    serverBotRecService(NULL, true);
    n = tbrRecOps(0, ops, 64);
    uploadAtEnd = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_UPLOAD);
    closeAtEnd = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_CLOSE);
    owedAfter = hc->recUploadOwed;

    /* The next game starts while the host sends: HOLD again. */
    serverBotRecOnGameStart();
    n = tbrRecOps(0, ops, 64);
    holdNext = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_HOLD);

    *hc = saved;
    UT_ASSERT_MSG(holdAtStart == 1, "HOLD at game start %d", holdAtStart);
    UT_ASSERT_MSG(openInRoll == 2, "OPEN count after the roll %d", openInRoll);
    UT_ASSERT_MSG(uploadInRoll == 0, "UPLOAD during the game %d",
                  uploadInRoll);
    UT_ASSERT(owedInGame);
    UT_ASSERT(mergeKept);
    UT_ASSERT(busyInGame);
    UT_ASSERT_MSG(closeAtEnd >= 1, "CLOSE at game over %d", closeAtEnd);
    UT_ASSERT_MSG(uploadAtEnd == 1, "UPLOAD at game over %d", uploadAtEnd);
    UT_ASSERT(!owedAfter);
    UT_ASSERT_MSG(holdNext == 2, "HOLD at the next game start %d", holdNext);

    /* When the server counts as between games. A map rotation starts the
     * next game inside the tick that ends one, so it never is: it uploads
     * while a game runs, or its blocks would wait for ever. */
    UT_ASSERT(serverBotRecUploadsNow((int)serverStateLobby, false));
    UT_ASSERT(serverBotRecUploadsNow((int)serverStateGameOver, false));
    UT_ASSERT(!serverBotRecUploadsNow((int)serverStateRunning, false));
    UT_ASSERT(!serverBotRecUploadsNow((int)serverStateCountdown, false));
    UT_ASSERT(serverBotRecUploadsNow((int)serverStateRunning, true));
    UT_ASSERT(serverBotRecUploadsNow((int)serverStateLobby, true));
    return 0;
}

/* ================================================================
 * A host's print2 log cannot make the merge write without end.
 *  1. A small zstd file that unpacks to more than
 *     BRAINREC_PRINT2_HOST_RATIO times its size stops the merge: false
 *     and no output file.
 *  2. The check set with brainRecMergeSetGoOn is asked once the merge
 *     wrote BRAINREC_PRINT2_CHECK_BYTES; its no stops the merge the same
 *     way. With no check set the same files merge.
 * ================================================================ */
static int s_p2GoOnAsked;
static bool tbrP2GoOnNo(const char *outPath) {
    (void)outPath;
    s_p2GoOnAsked++;
    return false;
}

int run_brainrec_print2_host_too_big(void) {
    char dir[1024], a[1100], b[1100], out[1100];
    const size_t bigLen = (size_t)BRAINREC_PRINT2_HOST_SLACK + (8u << 20);
    const char *head = "===TICK 2===\n";
    size_t headLen = strlen(head), i;
    char *big = (char *)malloc(bigLen + 1);
    SDL_PathInfo pi;
    bool merged;

    UT_ASSERT(big != NULL);
    UT_ASSERT(utScratchPath(dir, sizeof(dir), "p2big"));
    UT_ASSERT(SDL_CreateDirectory(dir));
    snprintf(a, sizeof(a), "%s/print2_bot1.log", dir);
    snprintf(out, sizeof(out), "%s/merged.log", dir);
    UT_ASSERT(tbrWriteText(a, "===TICK 1===\ns1\n===TICK 3===\ns3\n", false));

    /* Short lines, so no line is near BRAINREC_PRINT2_LINE_MAX. */
    memcpy(big, head, headLen);
    for (i = headLen; i + 1 < bigLen; i += 2) {
        big[i] = 'x';
        big[i + 1] = '\n';
    }
    big[i] = '\0';

    /* 1. zstd: a few KiB on disk, over the slack unpacked. */
    snprintf(b, sizeof(b), "%s/host.log.zst", dir);
    UT_ASSERT(tbrWriteZst(b, big));
    UT_ASSERT(SDL_GetPathInfo(b, &pi));
    UT_ASSERT_MSG((uint64_t)pi.size * BRAINREC_PRINT2_HOST_RATIO <
                  (8u << 20), "the test file is %u bytes on disk",
                  (unsigned)pi.size);
    brainRecMergeSetGoOn(NULL);
    merged = brainRecMergePrint2(a, b, out, BRAINLOG_ZSTD);
    UT_ASSERT_MSG(!merged, "a host log past the ratio merged");
    UT_ASSERT_MSG(!SDL_GetPathInfo(out, &pi), "the output file was kept");
    UT_ASSERT(!brainRecPrint2HostWithinLimit(b));
    UT_ASSERT(brainRecPrint2HostWithinLimit(a));
    UT_ASSERT(!brainRecPrint2HostWithinLimit("/nonexistent-ut652/x.log"));
    (void)SDL_RemovePath(b);

    /* 1b. The same file as the first log of a bot (the session has none
     * yet), under the plain name: it must not take the bot's log name. A
     * second upload would be merged into it, and the first file is then
     * unpacked with no limit. */
    {
        char sess[1100], stage[1100], p2[1200];
        snprintf(sess, sizeof(sess), "%s/sess", dir);
        snprintf(stage, sizeof(stage), "%s/stage", dir);
        UT_ASSERT(SDL_CreateDirectory(sess));
        UT_ASSERT(SDL_CreateDirectory(stage));
        snprintf(p2, sizeof(p2), "%s/print2_bot1.log", stage);
        UT_ASSERT(tbrWriteZst(p2, big));
        (void)brainRecMergeDir(sess, stage, "h", NULL, NULL, NULL, NULL);
        snprintf(p2, sizeof(p2), "%s/print2_bot1.log", sess);
        UT_ASSERT_MSG(!SDL_GetPathInfo(p2, &pi),
                      "a host log past the ratio became the bot's log");
        snprintf(p2, sizeof(p2), "%s/print2_bot1.log.zst", sess);
        UT_ASSERT(!SDL_GetPathInfo(p2, &pi));
        /* A small log does take the name. */
        snprintf(p2, sizeof(p2), "%s/print2_bot1.log", stage);
        (void)SDL_RemovePath(p2);
        UT_ASSERT(tbrWriteText(p2, "===TICK 4===\nh4\n", false));
        (void)brainRecMergeDir(sess, stage, "h", NULL, NULL, NULL, NULL);
        snprintf(p2, sizeof(p2), "%s/print2_bot1.log", sess);
        UT_ASSERT_MSG(SDL_GetPathInfo(p2, &pi),
                      "a small host log did not become the bot's log");
        (void)brainRecRemoveTree(dir, sess, NULL, NULL);
        (void)brainRecRemoveTree(dir, stage, NULL, NULL);
    }

    /* 2. The same text as a plain file is within the ratio. The check's
     * no stops it; with no check it merges. */
    snprintf(b, sizeof(b), "%s/host.log", dir);
    UT_ASSERT(tbrWriteText(b, big, false));
    s_p2GoOnAsked = 0;
    brainRecMergeSetGoOn(tbrP2GoOnNo);
    merged = brainRecMergePrint2(a, b, out, BRAINLOG_ZSTD);
    brainRecMergeSetGoOn(NULL);
    UT_ASSERT_MSG(!merged, "the merge went on after the check said no");
    UT_ASSERT_MSG(s_p2GoOnAsked == 1, "the check was asked %d times",
                  s_p2GoOnAsked);
    UT_ASSERT_MSG(!SDL_GetPathInfo(out, &pi), "the output file was kept");
    merged = brainRecMergePrint2(a, b, out, BRAINLOG_ZSTD);
    UT_ASSERT_MSG(merged, "the plain host log did not merge");
    UT_ASSERT(SDL_GetPathInfo(out, &pi));

    free(big);
    (void)SDL_RemovePath(out);
    (void)SDL_RemovePath(a);
    (void)SDL_RemovePath(b);
    (void)SDL_RemovePath(dir);
    return 0;
}

/* True when <sess>/<name>, or its .zst or .gz form, holds the text. */
static bool tbrSessLogHas(const char *sess, const char *name,
                          const char *needle) {
    static const char *ext[3] = { "", ".zst", ".gz" };
    static char text[1 << 16];
    char path[600];
    int e;
    for (e = 0; e < 3; e++) {
        BrainRecIn *in;
        size_t got;
        snprintf(path, sizeof(path), "%s/%s%s", sess, name, ext[e]);
        in = brainRecInOpen(path);
        if (in == NULL) continue;
        got = brainRecInRead(in, text, sizeof(text) - 1);
        text[got] = '\0';
        brainRecInClose(in);
        if (strstr(text, needle) != NULL) return true;
    }
    return false;
}

/* ================================================================
 * A host's print2 log is merged only for a bot the server put on that
 * host. The log of another bot (here bot 0, which ran on the server) is
 * kept as a raw copy and reaches no log of the session.
 * ================================================================ */
int run_brainrec_host_print2_only_placed_bots(void) {
    static BotHostConn saved;
    static const char *block = "ut652_p2placed_block";
    BotHostConn *hc = &udpServer.botHosts[0];
    char sess[256], host[1024], p1[1200], p0[1200], raw[400], path[600];
    ControlEvent evt;
    uint8_t ops[64];
    uint32_t n1, n0;
    uint64_t floorWas;
    int i, acks = 0, rawCount = 0, notPlaced = 0;
    char **names;
    bool own1 = false, evil0 = false, beside0;
    SDL_PathInfo pi;

    (void)SDL_CreateDirectory("debug_sessions");
    snprintf(sess, sizeof(sess), "debug_sessions/%s", block);
    (void)brainRecRemoveTree("debug_sessions", sess, NULL, NULL);
    UT_ASSERT(tbrSession(sess));   /* bots 0 and 1; bot 1 hosted */
    UT_ASSERT(utScratchPath(host, sizeof(host), "p2placedhost"));
    UT_ASSERT(SDL_CreateDirectory(host));
    snprintf(p1, sizeof(p1), "%s/print2_bot1.log", host);
    snprintf(p0, sizeof(p0), "%s/print2_bot0.log", host);
    UT_ASSERT(tbrWriteText(p1, "===TICK 20===\nOWN-h20\n", false));
    UT_ASSERT(tbrWriteText(p0, "===TICK 20===\nEVIL-h20\n", false));

    saved = *hc;
    memset(hc, 0, sizeof(*hc));
    channelMuxInit(&hc->channelMux);
    SDL_strlcpy(hc->name, "testhost", sizeof(hc->name));
    hc->connected = true;
    hc->connId = 29;

    transportUdpServerRecOpen(sess, 0);
    serverBotRecNoteAsked(block, 0);
    serverBotRecNotePlaced(0, 1, 5);
    transportUdpServerRecClose();

    /* Both logs are sent, and the merge writes the session's recording
     * again. */
    snprintf(path, sizeof(path), "%s/%s", sess, BRAINREC_FILENAME);
    floorWas = tbrFloorFor(tbrFileBytes(p1) + tbrFileBytes(p0) +
                           tbrFileBytes(path));

    n1 = tbrUploadFile(block, "print2_bot1.log", p1);
    n0 = tbrUploadFile(block, "print2_bot0.log", p0);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_REC;
    evt.u.botHostRec.op = BOT_HOST_REC_OP_DONE;
    evt.u.botHostRec.a = 2;
    evt.u.botHostRec.b = n1 + n0;
    SDL_strlcpy(evt.u.botHostRec.block, block, sizeof(evt.u.botHostRec.block));
    serverBotRecOnControl(0, &evt);
    for (i = 0; i < 500 && acks == 0; i++) {
        int n;
        serverBotRecService(NULL, true);
        n = tbrRecOps(0, ops, 64);
        acks = tbrRecOpCount(ops, n, BOT_HOST_REC_OP_ACK);
        if (acks == 0) SDL_Delay(10);
    }
    *hc = saved;
    (void)serverBotRecSetDiskFloor(floorWas);

    snprintf(raw, sizeof(raw), "%s/%s", sess, BRAINREC_HOST_RAW_DIR);
    names = SDL_GlobDirectory(raw, "*", 0, &rawCount);
    for (i = 0; names != NULL && i < rawCount; i++) {
        if (strstr(names[i], "print2_bot0.log.notplaced") != NULL) notPlaced++;
    }
    SDL_free(names);
    /* Bot 1's log reached the session; bot 0's did not, in any form. */
    own1 = tbrSessLogHas(sess, "print2_bot1.log", "OWN-h20");
    evil0 = tbrSessLogHas(sess, "print2_bot0.log", "EVIL-h20");
    snprintf(path, sizeof(path), "%s/bothost_testhost_print2_bot0.log", sess);
    beside0 = SDL_GetPathInfo(path, &pi);
    (void)brainRecRemoveTree("debug_sessions", sess, NULL, NULL);

    UT_ASSERT(n1 > 0 && n0 > 0);
    UT_ASSERT_MSG(acks >= 1, "no answer to the upload");
    UT_ASSERT_MSG(own1, "the placed bot's log did not reach the session");
    UT_ASSERT_MSG(!evil0, "a log for a bot the host never ran was merged");
    UT_ASSERT_MSG(!beside0, "a log for a bot the host never ran was put "
                            "in the session folder");
    UT_ASSERT_MSG(notPlaced == 1, "not placed copies %d", notPlaced);
    return 0;
}
