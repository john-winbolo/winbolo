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
 *Name:          Channel Mux
 *Filename:      channel_mux.c
 *Author:        John Morrison
 *Purpose:
 *  Implementation of the reliable-ordered channel multiplexer.
 *  See channel_mux.h for the model. Reuses the big-endian
 *  packU16/packU32 helpers from transport_udp_common.c so the
 *  channel frame shares the project's one serialization style.
 *********************************************************/

#include <stdio.h>  /* snprintf */
#include <string.h> /* strlen, strncmp */

#include "channel_mux.h"
#include "transport_udp_internal.h"

uint8_t g_netFixMask = NETFIX_ALL; /* the packet-loss fixes; see channel_mux.h */

void netFixDescribe(uint8_t mask, char *buf, size_t cap) {
    if (buf == NULL || cap == 0) return;
    snprintf(buf, cap, "767=%s 768=%s 770=%s 771=%s",
             (mask & NETFIX_767) ? "on" : "off",
             (mask & NETFIX_768) ? "on" : "off",
             (mask & NETFIX_770) ? "on" : "off",
             (mask & NETFIX_771) ? "on" : "off");
}

uint8_t netFixParseList(const char *list, int *badCount, char *bad,
                        size_t badCap) {
    static const struct {
        const char *word;
        uint8_t     bits;
    } kWords[] = {
        {"767", NETFIX_767}, {"768", NETFIX_768}, {"770", NETFIX_770},
        {"771", NETFIX_771}, {"all", NETFIX_ALL},
    };
    uint8_t named = 0u;
    const char *p = list;
    int nBad = 0;
    if (bad != NULL && badCap > 0) bad[0] = '\0';
    while (p != NULL && *p != '\0') {
        const char *end = strchr(p, ',');
        size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
        size_t i;
        bool known = false;
        /* Spaces round a word ("767, 771") are allowed. */
        while (len > 0 && *p == ' ') { p++; len--; }
        while (len > 0 && p[len - 1] == ' ') len--;
        for (i = 0; len > 0 && i < sizeof(kWords) / sizeof(kWords[0]); i++) {
            if (strlen(kWords[i].word) == len &&
                strncmp(kWords[i].word, p, len) == 0) {
                named = (uint8_t)(named | kWords[i].bits);
                known = true;
                break;
            }
        }
        if (!known && len > 0) {
            if (bad != NULL && badCap > 0) {
                size_t used = strlen(bad);
                if (used > 0 && used + 1 < badCap) {
                    bad[used++] = ',';
                    bad[used] = '\0';
                }
                if (used + 1 < badCap) {
                    size_t n = len < badCap - used - 1 ? len : badCap - used - 1;
                    memcpy(bad + used, p, n);
                    bad[used + n] = '\0';
                }
            }
            nBad++;
        }
        p = end != NULL ? end + 1 : NULL;
    }
    if (badCount != NULL) *badCount = nBad;
    return named;
}

uint8_t netFixParseOffList(const char *list, int *badCount, char *bad,
                           size_t badCap) {
    return (uint8_t)(NETFIX_ALL &
                     ~netFixParseList(list, badCount, bad, badCap));
}

/* Channel frame layout (one shared codec):
 *
 *   ackCount : u8
 *   repeat ackCount:  channelId u8, ackedSeq u32, highestSeen u32
 *                       ackedSeq  (exclusive): peer has received every seq <
 *                                  ackedSeq in order on that channel.
 *                       highestSeen (exclusive): one past the highest seq the
 *                                  peer has buffered, when a seq below it is
 *                                  missing; otherwise ackedSeq. So
 *                                  highestSeen > ackedSeq means a gap exists
 *                                  past the in-order point, which the sender
 *                                  fast-retransmits.
 *   segCount : u8
 *   repeat segCount:  channelId u8, seq u32, len u16, payload[len]
 *
 * Per-record sizes used by the parser bounds checks. */
#define CHANNEL_ACK_RECORD_SIZE 9  /* channelId(1) + ackedSeq(4) + highestSeen(4) */
#define CHANNEL_SEG_HEADER_SIZE 7  /* channelId(1) + seq(4) + len(2)        */

/* A standalone PACKET_CHANNEL datagram holding one ack per channel and one
 * whole control segment has to fit the send cap. channelBuildFrame never
 * splits a message-flavor segment, so a control segment that could not fit
 * beside the acks under UDP_MAX_SEND would never be sent at all.
 * 8 + 1 + 6 * 9 + 1 + 7 + 1024 = 1095 of 1232. */
BOLO_STATIC_ASSERT(PACKET_HEADER_SIZE + 1 +
                       CHANNEL_COUNT * CHANNEL_ACK_RECORD_SIZE + 1 +
                       CHANNEL_SEG_HEADER_SIZE + CHANNEL_CONTROL_SEG <=
                       UDP_MAX_SEND,
                   channel_control_segment_fits_one_send);

static uint32_t channelMin32(uint32_t a, uint32_t b) {
    return a < b ? a : b;
}

/* How far past the delivery cursor a best-effort segment may claim to sit and
 * still be followed on its own say-so, in multiples of that channel's own
 * window. This covers the everyday case — a short burst of loss leaves the
 * sender a few windows ahead — and it is deliberately small, because it is
 * also the furthest a single datagram can shift the cursor. Anything beyond it
 * needs a second segment to agree before the cursor moves (see the refusal
 * path in channelApplySegment), so the bound no longer has to be generous
 * enough to cover a long outage: being wrong out there is now temporary, and
 * the cost of guessing low is one segment while the two-segment resync runs. */
#define CHANNEL_BEST_EFFORT_JUMP_WINDOWS 4u

static uint32_t channelBestEffortMaxAhead(const ChannelState *c) {
    return c->window * CHANNEL_BEST_EFFORT_JUMP_WINDOWS;
}

/* Two sequence numbers close enough to be from the same sender at the same
 * moment: everything a best-effort sender has in flight spans less than one
 * window, since that is all its ring holds. */
static bool channelSeqAgrees(uint32_t a, uint32_t b, uint32_t window) {
    return (a - b) < window || (b - a) < window;
}

/* Indexing a ring by (seq % window) only stays consistent across the wrap at
 * 0xFFFFFFFF when the window divides 2^32, and the best-effort channels are the
 * ones expected to run that far: nothing acks them, so their sequence space
 * only ever climbs. */
BOLO_STATIC_ASSERT((CHANNEL_VOICE_WINDOW & (CHANNEL_VOICE_WINDOW - 1)) == 0,
                   voice_window_power_of_two);
BOLO_STATIC_ASSERT((CHANNEL_GAME_EFFECT_WINDOW &
                    (CHANNEL_GAME_EFFECT_WINDOW - 1)) == 0,
                   game_effect_window_power_of_two);

/* Retransmit timeout in ticks, derived from the RTT estimate. At the 50 Hz
 * tick (20 ms/tick) rttMs/10 is roughly two round trips; floored at 2 ticks
 * so a zero/unknown RTT still backs off rather than resending every tick. */
static uint32_t channelRtoTicks(const ChannelMux *m) {
    uint32_t rto = m->rttMs / 10;
    if (rto < 2) {
        rto = 2;
    }
    return rto;
}

void channelMuxInit(ChannelMux *m) {
    if (m == NULL) {
        return;
    }
    memset(m, 0, sizeof(*m));

    ChannelState *game = &m->ch[CHANNEL_GAME];
    game->window = CHANNEL_GAME_WINDOW;
    game->segSize = CHANNEL_GAME_SEG;
    game->sendLen = m->gameSendLen;
    game->sendData = &m->gameSendData[0][0];
    game->recvPresent = m->gameRecvPresent;
    game->recvLen = m->gameRecvLen;
    game->recvData = &m->gameRecvData[0][0];

    ChannelState *map = &m->ch[CHANNEL_MAP];
    map->window = CHANNEL_MAP_WINDOW;
    map->segSize = CHANNEL_MAP_SEG;
    map->sendLen = m->mapSendLen;
    map->sendData = &m->mapSendData[0][0];
    map->recvPresent = m->mapRecvPresent;
    map->recvLen = m->mapRecvLen;
    map->recvData = &m->mapRecvData[0][0];

    ChannelState *control = &m->ch[CHANNEL_CONTROL];
    control->window = CHANNEL_CONTROL_WINDOW;
    control->segSize = CHANNEL_CONTROL_SEG;
    control->sendLen = m->controlSendLen;
    control->sendData = &m->controlSendData[0][0];
    control->recvPresent = m->controlRecvPresent;
    control->recvLen = m->controlRecvLen;
    control->recvData = &m->controlRecvData[0][0];

    ChannelState *bulk = &m->ch[CHANNEL_BULK];
    bulk->window = CHANNEL_BULK_WINDOW;
    bulk->segSize = CHANNEL_BULK_SEG;
    bulk->sendLen = m->bulkSendLen;
    bulk->sendData = &m->bulkSendData[0][0];
    bulk->recvPresent = m->bulkRecvPresent;
    bulk->recvLen = m->bulkRecvLen;
    bulk->recvData = &m->bulkRecvData[0][0];

    ChannelState *gameEffect = &m->ch[CHANNEL_GAME_EFFECT];
    gameEffect->window = CHANNEL_GAME_EFFECT_WINDOW;
    gameEffect->segSize = CHANNEL_GAME_EFFECT_SEG;
    gameEffect->bestEffort = true;
    gameEffect->sendLen = m->gameEffectSendLen;
    gameEffect->sendData = &m->gameEffectSendData[0][0];
    gameEffect->recvPresent = m->gameEffectRecvPresent;
    gameEffect->recvLen = m->gameEffectRecvLen;
    gameEffect->recvData = &m->gameEffectRecvData[0][0];

    ChannelState *voice = &m->ch[CHANNEL_VOICE];
    voice->window = CHANNEL_VOICE_WINDOW;
    voice->segSize = CHANNEL_VOICE_SEG;
    voice->bestEffort = true;
    voice->sendLen = m->voiceSendLen;
    voice->sendData = &m->voiceSendData[0][0];
    voice->recvPresent = m->voiceRecvPresent;
    voice->recvLen = m->voiceRecvLen;
    voice->recvData = &m->voiceRecvData[0][0];

    for (int ch = 0; ch < CHANNEL_COUNT; ch++) {
        m->ch[ch].recvWindow = m->ch[ch].window;
        m->ch[ch].recvSegSize = m->ch[ch].segSize;
    }
}

size_t channelBulkWideSendBytes(uint32_t window, uint32_t segSize) {
    return (size_t)window * sizeof(uint16_t) + (size_t)window * segSize;
}

size_t channelBulkWideRecvBytes(uint32_t window, uint32_t segSize) {
    /* present first is fine for alignment: it is followed by the u16 lens
     * at an even offset (window rounded up to a multiple of 2). */
    size_t presentBytes = ((size_t)window * sizeof(bool) + 1u) & ~(size_t)1u;
    return presentBytes + (size_t)window * sizeof(uint16_t) +
           (size_t)window * segSize;
}

static bool channelBulkWideSizeOk(uint32_t window, uint32_t segSize) {
    return segSize > 0 && segSize <= CHANNEL_MAX_SEG &&
           window >= CHANNEL_BULK_WINDOW && window <= (1u << 20);
}

bool channelBulkUseWideSend(ChannelMux *m, void *storage, uint32_t window,
                            uint32_t segSize) {
    ChannelState *c;
    if (m == NULL || storage == NULL || !channelBulkWideSizeOk(window, segSize)) {
        return false;
    }
    c = &m->ch[CHANNEL_BULK];
    if (c->ackedSeq != c->nextSeq) {
        return false; /* live entries would move to other slots */
    }
    memset(storage, 0, channelBulkWideSendBytes(window, segSize));
    c->sendLen = (uint16_t *)storage;
    c->sendData = (uint8_t *)storage + (size_t)window * sizeof(uint16_t);
    c->window = window;
    c->segSize = segSize;
    c->txNext = c->nextSeq;
    c->rangeResend = true;
    c->retxNext = c->retxEnd = c->nextSeq;
    return true;
}

bool channelBulkUseWideRecv(ChannelMux *m, void *storage, uint32_t window,
                            uint32_t segSize) {
    ChannelState *c;
    uint32_t s;
    size_t presentBytes;
    if (m == NULL || storage == NULL || !channelBulkWideSizeOk(window, segSize)) {
        return false;
    }
    c = &m->ch[CHANNEL_BULK];
    for (s = 0; s < c->recvWindow; s++) {
        if (c->recvPresent[s]) {
            return false; /* a buffered segment would be lost */
        }
    }
    memset(storage, 0, channelBulkWideRecvBytes(window, segSize));
    presentBytes = ((size_t)window * sizeof(bool) + 1u) & ~(size_t)1u;
    c->recvPresent = (bool *)storage;
    c->recvLen = (uint16_t *)((uint8_t *)storage + presentBytes);
    c->recvData = (uint8_t *)storage + presentBytes +
                  (size_t)window * sizeof(uint16_t);
    c->recvWindow = window;
    c->recvSegSize = segSize;
    return true;
}

uint32_t channelBulkSendWindow(const ChannelMux *m) {
    return m != NULL ? m->ch[CHANNEL_BULK].window : 0;
}

uint32_t channelBulkRecvWindow(const ChannelMux *m) {
    return m != NULL ? m->ch[CHANNEL_BULK].recvWindow : 0;
}

bool channelBulkSendIdle(const ChannelMux *m) {
    if (m == NULL) return true;
    return m->streamCount == 0 &&
           m->ch[CHANNEL_BULK].ackedSeq == m->ch[CHANNEL_BULK].nextSeq;
}

void channelTick(ChannelMux *m, uint32_t tick, uint32_t rttMs) {
    if (m == NULL) {
        return;
    }
    m->curTick = tick;
    m->rttMs = rttMs;
}

void channelChargeBestEffortLeftover(ChannelMux *m) {
    int ch;
    if (m == NULL) {
        return;
    }
    for (ch = 0; ch < CHANNEL_COUNT; ch++) {
        ChannelState *c = &m->ch[ch];
        if (!c->bestEffort) {
            continue;
        }
        m->beBudgetSkipped[ch] += (c->nextSeq - c->txNext);
    }
}

/* Move backlog messages into the control window while it has room, oldest
 * first, so they take their sequence numbers in the order they were sent. */
static void channelControlRefill(ChannelMux *m) {
    ChannelState *c = &m->ch[CHANNEL_CONTROL];
    while (m->controlBacklogMsgs > 0 && (c->nextSeq - c->ackedSeq) < c->window) {
        uint32_t head = m->controlBacklogHead;
        uint16_t len = (uint16_t)(
            ((uint16_t)m->controlBacklog[head] << 8) |
            m->controlBacklog[(head + 1) % CHANNEL_CONTROL_BACKLOG]);
        uint32_t idx = c->nextSeq % c->window;
        uint8_t *seg = c->sendData + idx * c->segSize;
        uint32_t k;
        for (k = 0; k < len; k++) {
            seg[k] = m->controlBacklog[(head + 2 + k) % CHANNEL_CONTROL_BACKLOG];
        }
        c->sendLen[idx] = len;
        m->controlBacklogHead = (head + 2 + len) % CHANNEL_CONTROL_BACKLOG;
        m->controlBacklogCount -= 2u + len;
        m->controlBacklogMsgs--;
        c->nextSeq++;
    }
}

/* Append one message to the control backlog. False when it has no room. */
static bool channelControlQueue(ChannelMux *m, const uint8_t *msg,
                                uint16_t len) {
    uint32_t tail;
    uint32_t k;
    /* controlBacklogCount never exceeds the capacity, so the subtraction
     * cannot wrap. */
    if (2u + (uint32_t)len > CHANNEL_CONTROL_BACKLOG - m->controlBacklogCount) {
        return false;
    }
    tail = (m->controlBacklogHead + m->controlBacklogCount) %
           CHANNEL_CONTROL_BACKLOG;
    m->controlBacklog[tail] = (uint8_t)(len >> 8);
    m->controlBacklog[(tail + 1) % CHANNEL_CONTROL_BACKLOG] = (uint8_t)len;
    for (k = 0; k < len; k++) {
        m->controlBacklog[(tail + 2 + k) % CHANNEL_CONTROL_BACKLOG] =
            (msg != NULL) ? msg[k] : 0;
    }
    m->controlBacklogCount += 2u + len;
    m->controlBacklogMsgs++;
    return true;
}

bool channelSend(ChannelMux *m, uint8_t ch, const uint8_t *msg, uint16_t len) {
    if (m == NULL || ch >= CHANNEL_COUNT || ch == CHANNEL_BULK) {
        return false; /* usage error: bad id or wrong flavor */
    }
    ChannelState *c = &m->ch[ch];
    if (len > c->segSize) {
        return false; /* a message must fit one segment */
    }
    /* The control channel waits behind its window instead of refusing: a
     * join's sync replay is larger than the window and arrives in one tick.
     * Anything already waiting goes first, so a new message joins the
     * backlog whenever the backlog is not empty. A full backlog is the
     * overflow signal. */
    if (ch == CHANNEL_CONTROL) {
        channelControlRefill(m);
        if (m->controlBacklogMsgs > 0 ||
            (c->nextSeq - c->ackedSeq) >= c->window) {
            return channelControlQueue(m, msg, len);
        }
    }
    /* Window-bounded: never let more than `window` segments be unacked. */
    if ((c->nextSeq - c->ackedSeq) >= c->window) {
        return false; /* overflow signal — caller/transport disconnects */
    }
    uint32_t idx = c->nextSeq % c->window;
    c->sendLen[idx] = len;
    if (len > 0 && msg != NULL) {
        memcpy(c->sendData + idx * c->segSize, msg, len);
    }
    c->nextSeq++;
    return true;
}

void channelGetBestEffortStats(const ChannelMux *m, uint8_t ch,
                               uint32_t *outSent, uint32_t *outRingDropped,
                               uint32_t *outBudgetSkipped) {
    bool have = (m != NULL && ch < CHANNEL_COUNT && m->ch[ch].bestEffort);

    if (outSent != NULL) *outSent = have ? m->beSent[ch] : 0;
    if (outRingDropped != NULL) {
        *outRingDropped = have ? m->beRingDropped[ch] : 0;
    }
    if (outBudgetSkipped != NULL) {
        *outBudgetSkipped = have ? m->beBudgetSkipped[ch] : 0;
    }
}

bool channelSendBestEffort(ChannelMux *m, uint8_t ch, const uint8_t *msg,
                           uint16_t len) {
    if (m == NULL || ch >= CHANNEL_COUNT) {
        return false; /* usage error: bad id */
    }
    ChannelState *c = &m->ch[ch];
    if (!c->bestEffort) {
        return false; /* usage error: not a best-effort channel */
    }
    if (len > c->segSize) {
        return false; /* a message must fit one segment */
    }
    /* No ack ever drains this ring, so reclaim it here: when the window is
     * full, drop the oldest pending segment rather than block or fail. */
    if ((c->nextSeq - c->ackedSeq) >= c->window) {
        m->beRingDropped[ch]++;
        c->ackedSeq++;
        if (c->txNext < c->ackedSeq) {
            c->txNext = c->ackedSeq;
        }
    }
    uint32_t idx = c->nextSeq % c->window;
    c->sendLen[idx] = len;
    if (len > 0 && msg != NULL) {
        memcpy(c->sendData + idx * c->segSize, msg, len);
    }
    c->nextSeq++;
    return true;
}

/* Turn pending stream bytes into segments while the window has room. */
static void channelStreamRefill(ChannelMux *m) {
    ChannelState *c = &m->ch[CHANNEL_BULK];
    while (m->streamCount > 0 && (c->nextSeq - c->ackedSeq) < c->window) {
        uint32_t n = channelMin32(c->segSize, m->streamCount);
        uint32_t idx = c->nextSeq % c->window;
        uint8_t *seg = c->sendData + idx * c->segSize;
        uint32_t k;
        for (k = 0; k < n; k++) {
            seg[k] = m->streamBuf[(m->streamHead + k) % CHANNEL_STREAM_BUF];
        }
        c->sendLen[idx] = (uint16_t)n;
        m->streamHead = (m->streamHead + n) % CHANNEL_STREAM_BUF;
        m->streamCount -= n;
        c->nextSeq++;
    }
}

bool channelStreamSend(ChannelMux *m, uint8_t ch, const uint8_t *data,
                       uint32_t len) {
    if (m == NULL || ch != CHANNEL_BULK) {
        return false; /* usage error: only the bulk channel streams */
    }
    if (len == 0) {
        return true;
    }
    /* streamCount never exceeds CHANNEL_STREAM_BUF, so the subtraction stays
     * non-negative; phrasing the capacity check this way (rather than
     * streamCount + len) keeps it overflow-safe when len is large. Every
     * current caller streams bounded chunks, so this is defense-in-depth on a
     * generic primitive — the reject is the existing pending-buffer-full
     * signal, no state change. */
    if (len > CHANNEL_STREAM_BUF - m->streamCount) {
        return false; /* pending buffer full — overflow signal */
    }
    if (data != NULL) {
        uint32_t i;
        for (i = 0; i < len; i++) {
            m->streamBuf[(m->streamHead + m->streamCount + i) %
                         CHANNEL_STREAM_BUF] = data[i];
        }
    }
    m->streamCount += len;
    /* Form segments now so the first transmission can ride immediately. */
    channelStreamRefill(m);
    return true;
}

/* The highestSeen value for a channel's ack record: one past the highest
 * buffered seq when a seq below it is missing, otherwise the ack itself.
 *
 * Buffered is not the same as missing something. The application takes
 * segments off the channel when it chooses to (the client leaves the map and
 * game segments of a standalone frame for its next snapshot's drain), so the
 * ring can hold a run of segments that starts at expectedSeq and has no hole
 * in it. Reporting the top of that run told the sender there was a gap, and
 * it resent the whole run. Only a hole is reported: the first seq that is
 * absent has to lie below the highest one buffered.
 *
 * recvHighestSeq never runs more than one window past expectedSeq, since a
 * segment at or beyond expectedSeq + window is refused, so the walk is
 * bounded by the window. */
static uint32_t channelGapReport(const ChannelState *c) {
    uint32_t seq = c->expectedSeq;
    if (!NETFIX_ON(NETFIX_768)) {
        /* Before #768: the top of whatever is buffered, hole or not. */
        return (c->recvHighestSeq < c->expectedSeq) ? c->expectedSeq
                                                    : c->recvHighestSeq;
    }
    while (seq < c->recvHighestSeq && c->recvPresent[seq % c->recvWindow]) {
        seq++;
    }
    return (seq < c->recvHighestSeq) ? c->recvHighestSeq : c->expectedSeq;
}

int channelBuildFrame(ChannelMux *m, uint8_t *buf, int budget) {
    if (m == NULL || buf == NULL || budget < 2) {
        return 0;
    }

    /* Bring any pending stream bytes and waiting control messages into their
     * windows first; acks since the last frame may have made room. */
    channelStreamRefill(m);
    channelControlRefill(m);

    int pos = 0;
    int ackCountPos = pos;
    buf[pos++] = 0; /* ackCount placeholder */
    uint8_t ackCount = 0;

    int ch;
    for (ch = 0; ch < CHANNEL_COUNT; ch++) {
        ChannelState *c = &m->ch[ch];
        if (c->bestEffort) {
            continue; /* best-effort is never acked (ackDirty stays clear) */
        }
        if (!c->ackDirty) {
            continue;
        }
        /* Reserve one byte for the segCount field so the frame is always
         * well-formed even when the budget barely fits the acks. */
        if (ackCount == 255 || pos + CHANNEL_ACK_RECORD_SIZE + 1 > budget) {
            break; /* no room — leave ackDirty set, retry next frame */
        }
        buf[pos] = (uint8_t)ch;
        packU32(buf + pos + 1, c->expectedSeq);
        packU32(buf + pos + 5, channelGapReport(c)); /* never below the
                                                      * cumulative ack */
        pos += CHANNEL_ACK_RECORD_SIZE;
        ackCount++;
        c->ackDirty = false;
    }
    buf[ackCountPos] = ackCount;

    int segCountPos = pos;
    buf[pos++] = 0; /* segCount placeholder — always fits (budget >= 2) */
    uint8_t segCount = 0;

    uint32_t rto = channelRtoTicks(m);
    /* Segment order, and the one place it is decided. Not channel id order:
     * that puts CHANNEL_BULK (3) ahead of the two best-effort channels
     * (4 effect, 5 voice), and a live map transfer has as many segments
     * ready as the budget of every frame in the tick will hold, so effect
     * and voice were framed only once bulk ran out - which during a
     * download is never. Bulk is the one channel whose work is always
     * waiting and never urgent, so it is framed last and takes what the
     * others leave.
     *
     * This is an ordering inside one frame, not a change to any channel's
     * delivery: every segment carries its own channel id and sequence, each
     * channel keeps its own window, and a bulk segment that misses a frame
     * is framed by the next one. */
    static const uint8_t frameOrder[CHANNEL_COUNT] = {
        CHANNEL_GAME, CHANNEL_MAP, CHANNEL_CONTROL,
        CHANNEL_GAME_EFFECT, CHANNEL_VOICE, CHANNEL_BULK
    };
    int orderIdx;
    for (orderIdx = 0; orderIdx < CHANNEL_COUNT; orderIdx++) {
        ChannelState *c;
        ch = frameOrder[orderIdx];
        c = &m->ch[ch];
        if (c->bestEffort) {
            /* Drain-and-clear: frame each pending segment once, free its ring
             * slot, advance the cursor. No ack listing, no RTO, no retransmit
             * retention. */
            uint32_t seq = c->txNext;
            for (; seq < c->nextSeq; seq++) {
                uint32_t idx = seq % c->window;
                uint16_t slen = c->sendLen[idx];
                if (segCount == 255 ||
                    pos + CHANNEL_SEG_HEADER_SIZE + slen > budget) {
                    break; /* tight budget — the rest drain on a later frame */
                }
                buf[pos] = (uint8_t)ch;
                packU32(buf + pos + 1, seq);
                packU16(buf + pos + 5, slen);
                pos += CHANNEL_SEG_HEADER_SIZE;
                if (slen > 0) {
                    memcpy(buf + pos, c->sendData + idx * c->segSize, slen);
                }
                pos += slen;
                segCount++;
                m->beSent[ch]++;
                c->sendLen[idx] = 0; /* drained; nothing retained for retransmit */
            }
            c->txNext = seq;
            c->ackedSeq = seq; /* framed == done; recycle the ring without an ack */
            continue;
        }
        bool tailNonEmpty = (c->ackedSeq < c->nextSeq);

        /* A stalled tail (the transmit cursor has reached nextSeq but acks
         * have not caught up) past the RTO rewinds the cursor to ackedSeq:
         * the whole unacked window is retransmitted, walked out over as many
         * frames as the budget needs. An actively-advancing cursor keeps
         * lastTxTick fresh, so the RTO only fires once flow stalls — no
         * resend storm during steady transmission. */
        bool rtoExpired = tailNonEmpty && c->everSent &&
                          (m->curTick - c->lastTxTick) >= rto;
        bool emitted = false;
        if (c->rangeResend) {
            /* A wide ring: a timeout resends the first segments of the
             * tail, not all of it (CHANNEL_BULK_WIDE_RESEND). */
            if (rtoExpired) {
                c->retxNext = c->ackedSeq;
                c->retxEnd = channelMin32(c->ackedSeq + CHANNEL_BULK_WIDE_RESEND,
                                          c->txNext);
                if (c->retxEnd <= c->retxNext) {
                    c->retxEnd = channelMin32(c->ackedSeq + 1u, c->nextSeq);
                }
            }
            if (c->retxNext < c->ackedSeq) {
                c->retxNext = c->ackedSeq;
            }
            while (c->retxNext < c->retxEnd && c->retxNext < c->nextSeq) {
                uint32_t idx = c->retxNext % c->window;
                uint16_t slen = c->sendLen[idx];
                if (segCount == 255 ||
                    pos + CHANNEL_SEG_HEADER_SIZE + slen > budget) {
                    break;
                }
                buf[pos] = (uint8_t)ch;
                packU32(buf + pos + 1, c->retxNext);
                packU16(buf + pos + 5, slen);
                pos += CHANNEL_SEG_HEADER_SIZE;
                if (slen > 0) {
                    memcpy(buf + pos, c->sendData + idx * c->segSize, slen);
                }
                pos += slen;
                segCount++;
                emitted = true;
                c->retxNext++;
            }
            if (emitted || rtoExpired) {
                c->lastTxTick = m->curTick;
                c->everSent = true;
            }
        } else if (rtoExpired) {
            c->txNext = c->ackedSeq;
        }
        if (c->txNext < c->ackedSeq) {
            c->txNext = c->ackedSeq; /* acks moved the window forward */
        }
        if (c->txNext >= c->nextSeq) {
            continue; /* caught up on transmission — nothing to send */
        }

        uint32_t seq = c->txNext;
        for (; seq < c->nextSeq; seq++) {
            uint32_t idx = seq % c->window;
            uint16_t slen = c->sendLen[idx];
            if (segCount == 255 ||
                pos + CHANNEL_SEG_HEADER_SIZE + slen > budget) {
                break; /* tight budget — continue from here next frame */
            }
            buf[pos] = (uint8_t)ch;
            packU32(buf + pos + 1, seq);
            packU16(buf + pos + 5, slen);
            pos += CHANNEL_SEG_HEADER_SIZE;
            if (slen > 0) {
                memcpy(buf + pos, c->sendData + idx * c->segSize, slen);
            }
            pos += slen;
            segCount++;
            emitted = true;
        }
        c->txNext = seq; /* first sequence not yet transmitted this pass */
        if (emitted) {
            c->lastTxTick = m->curTick;
            c->everSent = true;
        }
    }
    buf[segCountPos] = segCount;
    return pos;
}

/* Apply a received segment to the recv-side reorder buffer. */
static void channelApplySegment(ChannelMux *m, uint8_t ch, uint32_t seq,
                                const uint8_t *payload, uint16_t slen) {
    ChannelState *c = &m->ch[ch];
    if (c->bestEffort) {
        /* No ack for best-effort. Deliver-on-arrival with no reorder hold.
         * Everything below is a distance, never a sum: (seq - expectedSeq) on
         * uint32_t is exact across the wrap at 0xFFFFFFFF, while a sum like
         * expectedSeq + window collapses to a small number once the cursor
         * nears the top and every comparison against it then reads backwards —
         * one segment claiming a seq up there would wedge the channel for the
         * rest of the connection, with no reset to recover it. */
        uint32_t ahead = seq - c->expectedSeq;
        uint32_t behind = c->expectedSeq - seq;
        if (ahead >= c->window && behind <= c->window) {
            /* Just behind the cursor: already delivered, or skipped past while
             * it moved on. Everything the sender has in flight spans less than
             * a window, so a reordered or duplicated copy of it lands here —
             * dropped quietly, with no effect on anything below. */
            return;
        }
        if (ahead >= channelBestEffortMaxAhead(c)) {
            /* Too far from the cursor in either direction to be the sender we
             * are tracking (a seq behind the cursor reads as a distance just
             * under 2^32, so one test covers both sides). One datagram is not
             * evidence of anything: remember the number and drop the segment.
             * A forgery is ignored entirely, because nothing corroborates it. */
            if (!c->refusedValid ||
                !channelSeqAgrees(seq, c->refusedSeq, c->window)) {
                c->refusedSeq = seq;
                c->refusedValid = true;
                return;
            }
            /* A second refusal agreeing with the first: two segments from the
             * same place, and that place is not where the cursor is. The cursor
             * is what is wrong then — it ran ahead of a sender that fell behind
             * (or was pushed there), or the sender ran ahead of it — so
             * resynchronise onto the traffic. No cursor position is permanent,
             * which is what keeps one bad segment from owning the channel.
             * Nothing buffered belongs to the new position. */
            uint32_t s;
            for (s = 0; s < c->window; s++) {
                c->recvPresent[s] = false;
            }
            c->expectedSeq = seq;
            ahead = 0;
        }
        c->refusedValid = false; /* an accepted segment vouches for the cursor */
        if (ahead >= c->window) {
            /* Jumped beyond the window — drop the oldest to make room rather
             * than wait (best-effort never stalls on a gap). The cursor lands
             * at seq - window + 1; only a window of slots can hold anything, so
             * the clear stops there however far the cursor moves. */
            uint32_t advance = ahead - c->window + 1;
            uint32_t clear = channelMin32(advance, c->window);
            uint32_t n;
            for (n = 0; n < clear; n++) {
                c->recvPresent[(c->expectedSeq + n) % c->window] = false;
            }
            c->expectedSeq += advance;
        }
        uint32_t idx = seq % c->window;
        if (c->recvPresent[idx]) {
            return; /* duplicate */
        }
        c->recvPresent[idx] = true;
        c->recvLen[idx] = slen;
        if (slen > 0) {
            memcpy(c->recvData + idx * c->segSize, payload, slen);
        }
        return;
    }
    /* Any segment (even a duplicate or out-of-window one) re-arms the ack,
     * so a dropped ack is recovered by the sender's next retransmit. */
    c->ackDirty = true;
    if (seq < c->expectedSeq) {
        return; /* already delivered — dedup */
    }
    if (seq >= c->expectedSeq + c->recvWindow) {
        return; /* beyond the reorder window — drop, sender will resend */
    }
    uint32_t idx = seq % c->recvWindow;
    if (c->recvPresent[idx]) {
        return; /* already buffered — dedup */
    }
    c->recvPresent[idx] = true;
    if (seq + 1 > c->recvHighestSeq) {
        c->recvHighestSeq = seq + 1; /* in-window accept lifts the gap bound */
    }
    c->recvLen[idx] = slen;
    if (slen > 0) {
        memcpy(c->recvData + idx * c->recvSegSize, payload, slen);
    }
}

int channelRecvFrame(ChannelMux *m, const uint8_t *buf, int len) {
    if (m == NULL || buf == NULL || len < 1) {
        return -1;
    }
    int pos = 0;
    uint8_t ackCount = buf[pos++];

    uint8_t i;
    for (i = 0; i < ackCount; i++) {
        if (pos + CHANNEL_ACK_RECORD_SIZE > len) {
            return -1; /* truncated ack record */
        }
        uint8_t ch = buf[pos];
        uint32_t ackVal = unpackU32(buf + pos + 1);
        uint32_t highestSeen = unpackU32(buf + pos + 5);
        pos += CHANNEL_ACK_RECORD_SIZE;
        if (ch < CHANNEL_COUNT) {
            ChannelState *c = &m->ch[ch];
            /* Advance only forward and never past nextSeq — a stale or
             * hostile ack can neither rewind nor overrun the send window. */
            if (ackVal > c->ackedSeq && ackVal <= c->nextSeq) {
                c->ackedSeq = ackVal;
                if (c->txNext < c->ackedSeq) {
                    c->txNext = c->ackedSeq;
                }
                c->nakIssued = false; /* forward progress re-arms a future NAK */
            }
            /* A reported gap (the peer holds segments past the in-order point)
             * rewinds the transmit cursor once, so the existing send loop
             * resends the unacked tail a full RTO before the timeout would. */
            if (!c->bestEffort && c->ackedSeq < c->nextSeq &&
                highestSeen > c->ackedSeq && !c->nakIssued) {
                if (c->rangeResend) {
                    /* A wide ring: resend from the gap up to what the peer
                     * holds past it, at most CHANNEL_BULK_WIDE_RESEND. */
                    uint32_t end = channelMin32(highestSeen, c->txNext);
                    end = channelMin32(end, c->ackedSeq + CHANNEL_BULK_WIDE_RESEND);
                    if (end <= c->ackedSeq) end = c->ackedSeq + 1u;
                    c->retxNext = c->ackedSeq;
                    c->retxEnd = channelMin32(end, c->nextSeq);
                } else {
                    c->txNext = c->ackedSeq;   /* resend the unacked tail next frame */
                }
                c->nakIssued = true;       /* one fast-retransmit per stall point */
            }
        }
    }

    if (pos + 1 > len) {
        return -1; /* missing segCount */
    }
    uint8_t segCount = buf[pos++];

    for (i = 0; i < segCount; i++) {
        if (pos + CHANNEL_SEG_HEADER_SIZE > len) {
            return -1; /* truncated segment header */
        }
        uint8_t ch = buf[pos];
        uint32_t seq = unpackU32(buf + pos + 1);
        uint16_t slen = unpackU16(buf + pos + 5);
        pos += CHANNEL_SEG_HEADER_SIZE;
        if (pos + (int)slen > len) {
            return -1; /* payload runs past the buffer */
        }
        if (ch < CHANNEL_COUNT && slen <= m->ch[ch].recvSegSize) {
            channelApplySegment(m, ch, seq, buf + pos, slen);
        }
        pos += slen;
    }
    return pos;
}

bool channelReceive(ChannelMux *m, uint8_t ch, uint8_t *out, uint16_t *outLen) {
    if (m == NULL || ch >= CHANNEL_COUNT || out == NULL || outLen == NULL) {
        return false;
    }
    ChannelState *c = &m->ch[ch];
    uint32_t idx = c->expectedSeq % c->recvWindow;
    if (!c->recvPresent[idx]) {
        return false; /* gap not yet filled — nothing to deliver in order */
    }
    *outLen = c->recvLen[idx];
    if (c->recvLen[idx] > 0) {
        memcpy(out, c->recvData + idx * c->recvSegSize, c->recvLen[idx]);
    }
    c->recvPresent[idx] = false;
    c->expectedSeq++;
    /* The delivery point is what the ack reports, so moving it is news for
     * the sender. Arrival already arms the ack, which covers a segment taken
     * as it arrives. One held and taken later, after an ack has gone out,
     * would otherwise never be acknowledged unless more traffic happened to
     * arrive: the sender kept it in its window until the retransmit timeout
     * and resent it. #768 off: not armed here, as before. */
    if (!c->bestEffort && NETFIX_ON(NETFIX_768)) {
        c->ackDirty = true;
    }
    return true;
}

bool channelReceiveBestEffort(ChannelMux *m, uint8_t ch, uint8_t *out,
                              uint16_t *outLen) {
    if (m == NULL || ch >= CHANNEL_COUNT || out == NULL || outLen == NULL) {
        return false;
    }
    ChannelState *c = &m->ch[ch];
    if (!c->bestEffort) {
        return false; /* usage error: not a best-effort channel */
    }
    /* Return the lowest buffered seq at or above the cursor, advancing past
     * any skipped (never-arrived) seqs below it — no waiting on a gap. The
     * loop counts slots instead of stopping at expectedSeq + window: that sum
     * wraps to a value below the cursor once it nears the top of the sequence
     * space, which would end the loop before its first slot and leave the
     * channel unable to deliver anything again. */
    uint32_t n;
    for (n = 0; n < c->window; n++) {
        uint32_t seq = c->expectedSeq + n;
        uint32_t idx = seq % c->window;
        if (c->recvPresent[idx]) {
            *outLen = c->recvLen[idx];
            if (c->recvLen[idx] > 0) {
                memcpy(out, c->recvData + idx * c->segSize, c->recvLen[idx]);
            }
            c->recvPresent[idx] = false;
            c->expectedSeq = seq + 1;
            return true;
        }
    }
    return false; /* nothing buffered in the window */
}

uint32_t channelResetSend(ChannelMux *m, uint8_t ch) {
    if (m == NULL || ch >= CHANNEL_COUNT) {
        return 0;
    }
    ChannelState *c = &m->ch[ch];
    /* Clear the live (unacked) ring entries, then collapse the window: the
     * tail is gone, so channelBuildFrame finds nothing to retransmit. The
     * loop spans at most one window since live seqs are always contiguous. */
    uint32_t seq;
    for (seq = c->ackedSeq; seq < c->nextSeq; seq++) {
        c->sendLen[seq % c->window] = 0;
    }
    c->ackedSeq = c->nextSeq;
    c->txNext = c->nextSeq;
    c->retxNext = c->retxEnd = c->nextSeq;
    c->nakIssued = false; /* no outstanding stall after a send reset */
    /* The stream channel also carries un-segmentized bytes in the shared
     * staging buffer; collapsing the window without dropping them would let a
     * stale tail segmentize into the post-reset sequence space and corrupt the
     * re-based stream. Drop the pending bytes so the reset is complete. */
    if (ch == CHANNEL_BULK) {
        m->streamHead = 0;
        m->streamCount = 0;
    }
    /* Likewise the control channel's backlog: those messages were sent before
     * the reset and must not take sequence numbers after it. */
    if (ch == CHANNEL_CONTROL) {
        m->controlBacklogHead = 0;
        m->controlBacklogCount = 0;
        m->controlBacklogMsgs = 0;
    }
    return c->nextSeq;
}

void channelResetExpected(ChannelMux *m, uint8_t ch, uint32_t newExpected) {
    if (m == NULL || ch >= CHANNEL_COUNT) {
        return;
    }
    ChannelState *c = &m->ch[ch];
    if (newExpected <= c->expectedSeq) {
        return; /* no rewind: at or below the current baseline is a no-op */
    }
    /* Discard buffered segments below the new baseline. Only seqs in
     * [expectedSeq, expectedSeq + window) can be present, so capping the
     * clear at the window bounds the loop and never touches a slot holding a
     * still-deliverable seq >= newExpected. */
    uint32_t clearEnd = newExpected;
    if (clearEnd > c->expectedSeq + c->recvWindow) {
        clearEnd = c->expectedSeq + c->recvWindow;
    }
    uint32_t seq;
    for (seq = c->expectedSeq; seq < clearEnd; seq++) {
        c->recvPresent[seq % c->recvWindow] = false;
    }
    c->expectedSeq = newExpected;
    if (c->recvHighestSeq < c->expectedSeq) {
        c->recvHighestSeq = c->expectedSeq; /* no false gap across the reset */
    }
}
