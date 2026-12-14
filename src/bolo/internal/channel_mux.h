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
 *Filename:      channel_mux.h
 *Author:        John Morrison
 *Purpose:
 *  One reliability primitive: N independent reliable-ordered
 *  substreams (channels) carried over UDP, built and tested
 *  entirely off-socket. The transport shuttles the byte frames
 *  this module builds and consumes; it owns no socket itself.
 *
 *  Channels 0-2 are message-flavor (each send is one whole
 *  logical message delivered in order, exactly once). Channel 3
 *  is stream-flavor (a byte stream split into segments and
 *  reassembled in order on the far side — the bulk transfer
 *  fragmentation layer, no separate chunker).
 *
 *  One cumulative-ack / full-tail-resend / window-bounded core
 *  with a receive-side reorder buffer serves both flavors. One
 *  shared channel-frame codec (ack list + segment list) carries
 *  the bytes; channelRecvFrame is the single bounds-checked
 *  parse site.
 *
 *  T2 (sim internals): includable within src/bolo/, src/server/,
 *  and tests/unit/ only.
 *********************************************************/

#ifndef CHANNEL_MUX_H
#define CHANNEL_MUX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The packet-loss fixes, one bit each, for A/B tests under loss. A set bit
 * runs the fix; a clear bit runs the code from before it. The wire format is
 * the same either way. Defined in channel_mux.c, all set at start. One mask
 * for the process. WinBoloDS: -netfix-off <list> clears bits at start, and
 * the console's "netfix" command changes them under the server mutex. The
 * client: the Network Info checkbox sets NETFIX_768, the only fix with a
 * client half, live; a game the client hosts runs its server half by the
 * same bit, with the other fixes on.
 *   NETFIX_767  server: the pill list every 100 ms (clear: full sync only).
 *   NETFIX_768  server: pill and base capture events reliable; both sides:
 *               the gap report only for real holes and the ack on a late
 *               take; client: the snapshot drain limits.
 *   NETFIX_770  server: the input loop reads on to the ack trailer.
 *   NETFIX_771  server: the input copy test, a stall wait of 6 (clear: 4),
 *               the action marker rules and the jitter-buffer fill cap. */
#define NETFIX_767 0x01u
#define NETFIX_768 0x02u
#define NETFIX_770 0x04u
#define NETFIX_771 0x08u
#define NETFIX_ALL 0x0Fu
extern uint8_t g_netFixMask;
#define NETFIX_ON(bit) ((g_netFixMask & (bit)) != 0u)
/* "767=on 768=off 770=on 771=on" for a log line. */
void netFixDescribe(uint8_t mask, char *buf, size_t cap);
/* The -netfix-off list: comma-separated PR numbers of 767, 768, 770 and
 * 771, or "all". Answers the mask with those bits cleared from NETFIX_ALL.
 * A word that is not one of them goes in *bad (the count in the answer of
 * badCount, when not NULL) and is skipped. */
uint8_t netFixParseOffList(const char *list, int *badCount, char *bad,
                           size_t badCap);
/* The bits a list of the same words names (0 for an empty list). The
 * WinBoloDS console's "netfix on/off <list>" uses it. Bad words as for
 * netFixParseOffList. */
uint8_t netFixParseList(const char *list, int *badCount, char *bad,
                        size_t badCap);

/* Fixed channel identities and the channel count. Channels 0-2 carry
 * discrete messages; channel 3 carries a byte stream; channels 4 and 5
 * carry best-effort (fire-and-forget) messages. */
enum {
    CHANNEL_GAME        = 0,
    CHANNEL_MAP         = 1,
    CHANNEL_CONTROL     = 2,
    CHANNEL_BULK        = 3,
    CHANNEL_GAME_EFFECT = 4,
    CHANNEL_VOICE       = 5,
    CHANNEL_COUNT       = 6
};

/* Per-channel window depth and segment size. Each channel sizes its rings
 * to its own traffic instead of one uniform pair, so the high-rate game
 * channel can be deep with tiny segments while control / bulk keep room for
 * large messages — without the cross-product memory blowup a uniform raise
 * would cost. window is the physical depth of that channel's send / receive
 * rings: live (unacked / buffered) sequence numbers are always contiguous
 * and fewer than the window, so indexing a ring by (seq % window) never
 * aliases two live entries. segSize is the largest payload one segment may
 * carry; a message-flavor send larger than it is rejected, a stream-flavor
 * send is split into pieces no larger than it. */
#define CHANNEL_GAME_WINDOW    512  /* game events <= GAME_EVENT_MAX_WIRE_SIZE */
#define CHANNEL_GAME_SEG        16
#define CHANNEL_MAP_WINDOW     128  /* map events are also GameEvents          */
#define CHANNEL_MAP_SEG         16
#define CHANNEL_CONTROL_WINDOW 64   /* unacked control events in flight; a
                                     * burst larger than this (the join sync
                                     * replay) waits in the backlog behind it,
                                     * see CHANNEL_CONTROL_BACKLOG             */
#define CHANNEL_CONTROL_SEG   1024  /* one control event = one segment = one
                                     * datagram. Must hold the worst-case
                                     * control message (the full BRAIN_LIST:
                                     * type(1) + bodyLen(2) + body(897) = 900)
                                     * yet stay budget-safe: a segment plus the
                                     * channel-frame overhead and packet header
                                     * must fit the send cap UDP_MAX_SEND with
                                     * room for coalesced acks. 1024 clears
                                     * both; channel_mux.c asserts the second. */
#define CHANNEL_BULK_WINDOW     96  /* provisional: bandwidth-delay product set
                                     * when bulk transfer moves here           */
#define CHANNEL_BULK_SEG       256  /* stream segments                         */
#define CHANNEL_GAME_EFFECT_WINDOW 64  /* best-effort ephemeral game events;
                                        * sized to one tick's burst + margin,
                                        * not retransmit depth                */
#define CHANNEL_GAME_EFFECT_SEG    16  /* one GameEvent, like CHANNEL_GAME    */
#define CHANNEL_VOICE_WINDOW    8   /* best-effort 20 ms voice frames; the
                                     * server multiplexes up to 4 forwarded
                                     * talkers into one recipient ring, so
                                     * this is ~2 ticks of headroom          */
#define CHANNEL_VOICE_SEG     128   /* [fromPlayer][seq][flags] + one Opus
                                     * frame; 24 kbps constrained VBR over
                                     * 20 ms stays well under this           */

/* Largest segSize over all channels, so a caller can size one scratch
 * receive buffer that fits a segment from any channel. */
#define CHANNEL_MAX_SEG 1024

/* A wide bulk ring: a larger CHANNEL_BULK window, for a link that moves a
 * lot of data (a Bot Host's recording upload). The built-in ring holds 96
 * segments of 256 bytes (24 KB in flight), which at one ack per 20 ms tick
 * caps the channel near 1.2 MB/s. A wide ring holds CHANNEL_BULK_WIDE_WINDOW
 * segments of CHANNEL_BULK_WIDE_SEG bytes (1.25 MiB in flight); two of its
 * segments fill one datagram.
 *
 * The caller owns the storage (channelBulkWideSendBytes /
 * channelBulkWideRecvBytes bytes) and attaches it with channelBulkUseWideSend
 * or channelBulkUseWideRecv. channelMuxInit goes back to the built-in rings
 * and never frees the storage. Only the receive side decides how much a
 * peer may send, so a sender attaches a wide send ring only after the peer
 * said that its receive ring is wide (and how wide). */
#define CHANNEL_BULK_WIDE_WINDOW 2048
#define CHANNEL_BULK_WIDE_SEG     640

/* With a wide send ring, a reported gap or a retransmit timeout resends at
 * most this many segments from the first one missing, not the whole unacked
 * tail: the tail can be 2048 segments, and the receiver keeps every segment
 * past the gap that arrived. */
#define CHANNEL_BULK_WIDE_RESEND 256

/* Capacity of the stream channel's pending-byte staging buffer. Bytes
 * handed to channelStreamSend wait here until the window has room to turn
 * them into segments. */
#define CHANNEL_STREAM_BUF 65536

/* Capacity in bytes of the control channel's backlog: whole messages that
 * channelSend has taken for CHANNEL_CONTROL while its window was full, kept
 * as [len u16][bytes] and moved into the window, oldest first, as acks free
 * room. A send is refused only when this is full too.
 *
 * Sized for the largest join sync replay the caps allow, since the replay
 * goes onto a joiner's channel in one tick, before anything can be acked.
 * JOIN_REPLAY_BACKLOG_MAX in udp_server_control.c counts it from the caps and
 * a static assertion there fails the build when the replay no longer fits.
 * The fix for that is to move the data that grew onto CHANNEL_BULK, as brain
 * docs and the bot-name catalogue were, not to raise this: every connection
 * pays for it in memory. At the current caps the replay is 112,231 bytes:
 *
 *   scenario panels, 32 lists of 1,025                             32,800
 *   events published live during the join, 32 x 1,026              32,832
 *   165 small records x 133                                        21,945
 *   script settings, 49 x 170                                       8,330
 *   brain announces, 16 x 526                                       8,416
 *   six whole-segment events x 1,026                                6,156
 *   scenario rules, 3 fragments x 584                               1,752
 *
 * rounded up to 120 KiB. Neither brain docs nor the bot-name catalogue is in
 * it: both go on CHANNEL_BULK when a client asks, where they used to be 273 KB
 * and 71 KB of the replay. The ring is indexed modulo this size, so it need
 * not be a power of two.
 *
 * The cost is real memory, not reserved address space: transportUdpServerCreate
 * zeroes the whole server struct and channelMuxInit zeroes each mux, so every
 * backlog is written and resident. It adds 120 KiB to each mux, about 5.6 MiB
 * to a process that runs the UDP server (16 player and 32 spectator muxes),
 * and 120 KiB to a client. */
#define CHANNEL_CONTROL_BACKLOG (120u * 1024u)

/* Per-channel reliability state. ackedSeq / expectedSeq are exclusive
 * upper bounds (matching the shipped queue model: "confirmed up to here,
 * exclusive"). The ring storage lives in the owning ChannelMux, sized to
 * this channel's {window, segSize}; channelMuxInit points window / segSize
 * and the five ring pointers below at it. A ring entry's payload starts at
 * (sendData + idx * segSize); sendLen[idx] gives its length. */
typedef struct {
    uint32_t window;       /* this channel's send ring depth           */
    uint32_t segSize;      /* this channel's max send segment payload   */
    uint32_t recvWindow;   /* this channel's receive ring depth: equal to
                            * window except with a wide bulk ring        */
    uint32_t recvSegSize;  /* this channel's max receive segment payload */
    bool     bestEffort;   /* signals the frame builder/applier to skip
                            * acks, RTO, and reorder-hold for this channel */

    /* Send side. */
    uint32_t nextSeq;      /* next sequence number to assign           */
    uint32_t ackedSeq;     /* peer has received every seq < ackedSeq   */
    uint32_t txNext;       /* next seq to (re)transmit; walks forward,
                            * rewound to ackedSeq on a retransmit timeout */
    uint32_t lastTxTick;   /* tick of the most recent transmission      */
    bool     everSent;     /* lastTxTick is meaningful once true        */
    uint16_t *sendLen;     /* [window]                                  */
    uint8_t  *sendData;    /* [window * segSize], row stride = segSize  */

    /* Receive side. */
    uint32_t expectedSeq;  /* next in-order seq to deliver (the ack we emit) */
    bool     ackDirty;     /* an ack for this channel is waiting to be sent  */
    bool     *recvPresent; /* [window]                                  */
    uint16_t *recvLen;     /* [window]                                  */
    uint8_t  *recvData;    /* [window * segSize], row stride = segSize  */

    /* Best-effort resync state (unused by the reliable channels). A segment
     * too far from the delivery cursor to be followed on its own is recorded
     * here instead of acted on; a later one agreeing with it re-bases the
     * cursor onto where the traffic actually is. Cleared by any accepted
     * segment, so the two have to be consecutive. */
    uint32_t refusedSeq;   /* the last refused sequence number           */
    bool     refusedValid; /* refusedSeq holds a candidate               */

    /* Fast-retransmit (NAK) state. */
    uint32_t recvHighestSeq; /* exclusive upper bound on the highest seq
                              * accepted on the receive side; reported as
                              * highestSeen when a seq below it is missing,
                              * so the peer can spot a gap                    */
    bool     nakIssued;    /* a fast-retransmit fired for the current stall;
                            * cleared when the cumulative ack advances, so each
                            * distinct gap rewinds the tail at most once     */

    /* Range resend (a wide send ring only). A gap or a retransmit timeout
     * resends [retxNext, retxEnd) ahead of new segments, instead of
     * rewinding txNext to ackedSeq. */
    bool     rangeResend;
    uint32_t retxNext;
    uint32_t retxEnd;
} ChannelState;

typedef struct ChannelMux {
    uint32_t curTick;      /* last tick handed to channelTick         */
    uint32_t rttMs;        /* last RTT estimate handed to channelTick */
    ChannelState ch[CHANNEL_COUNT];

    /* Per-channel ring storage, each sized to its own {window, segSize}.
     * ChannelState pointers above are wired here in channelMuxInit, so the
     * whole mux stays a plain value type with no heap allocation. */
    uint16_t gameSendLen[CHANNEL_GAME_WINDOW];
    uint8_t  gameSendData[CHANNEL_GAME_WINDOW][CHANNEL_GAME_SEG];
    bool     gameRecvPresent[CHANNEL_GAME_WINDOW];
    uint16_t gameRecvLen[CHANNEL_GAME_WINDOW];
    uint8_t  gameRecvData[CHANNEL_GAME_WINDOW][CHANNEL_GAME_SEG];

    uint16_t mapSendLen[CHANNEL_MAP_WINDOW];
    uint8_t  mapSendData[CHANNEL_MAP_WINDOW][CHANNEL_MAP_SEG];
    bool     mapRecvPresent[CHANNEL_MAP_WINDOW];
    uint16_t mapRecvLen[CHANNEL_MAP_WINDOW];
    uint8_t  mapRecvData[CHANNEL_MAP_WINDOW][CHANNEL_MAP_SEG];

    uint16_t controlSendLen[CHANNEL_CONTROL_WINDOW];
    uint8_t  controlSendData[CHANNEL_CONTROL_WINDOW][CHANNEL_CONTROL_SEG];
    bool     controlRecvPresent[CHANNEL_CONTROL_WINDOW];
    uint16_t controlRecvLen[CHANNEL_CONTROL_WINDOW];
    uint8_t  controlRecvData[CHANNEL_CONTROL_WINDOW][CHANNEL_CONTROL_SEG];

    uint16_t bulkSendLen[CHANNEL_BULK_WINDOW];
    uint8_t  bulkSendData[CHANNEL_BULK_WINDOW][CHANNEL_BULK_SEG];
    bool     bulkRecvPresent[CHANNEL_BULK_WINDOW];
    uint16_t bulkRecvLen[CHANNEL_BULK_WINDOW];
    uint8_t  bulkRecvData[CHANNEL_BULK_WINDOW][CHANNEL_BULK_SEG];

    uint16_t gameEffectSendLen[CHANNEL_GAME_EFFECT_WINDOW];
    uint8_t  gameEffectSendData[CHANNEL_GAME_EFFECT_WINDOW][CHANNEL_GAME_EFFECT_SEG];
    bool     gameEffectRecvPresent[CHANNEL_GAME_EFFECT_WINDOW];
    uint16_t gameEffectRecvLen[CHANNEL_GAME_EFFECT_WINDOW];
    uint8_t  gameEffectRecvData[CHANNEL_GAME_EFFECT_WINDOW][CHANNEL_GAME_EFFECT_SEG];

    uint16_t voiceSendLen[CHANNEL_VOICE_WINDOW];
    uint8_t  voiceSendData[CHANNEL_VOICE_WINDOW][CHANNEL_VOICE_SEG];
    bool     voiceRecvPresent[CHANNEL_VOICE_WINDOW];
    uint16_t voiceRecvLen[CHANNEL_VOICE_WINDOW];
    uint8_t  voiceRecvData[CHANNEL_VOICE_WINDOW][CHANNEL_VOICE_SEG];

    /* Stream channel (CHANNEL_BULK) pending-byte ring. */
    uint8_t  streamBuf[CHANNEL_STREAM_BUF];
    uint32_t streamHead;   /* ring read index                  */
    uint32_t streamCount;  /* bytes waiting to be segmentized   */

    /* Control channel (CHANNEL_CONTROL) backlog ring: whole messages waiting
     * for room in the window, each stored as [len u16 BE][len bytes]. */
    uint8_t  controlBacklog[CHANNEL_CONTROL_BACKLOG];
    uint32_t controlBacklogHead;   /* ring read index                   */
    uint32_t controlBacklogCount;  /* bytes queued, prefixes included   */
    uint32_t controlBacklogMsgs;   /* messages queued                   */

    /* What became of each best-effort channel's traffic. Nothing acks these
     * channels, so a segment that never reaches the wire leaves no trace in
     * the protocol: the ring drops its oldest entry to make room, and a frame
     * that runs out of packet budget leaves the rest behind. A tick builds
     * several frames, so most of the latter goes out later in the same tick;
     * what is still pending once the tick's last frame is built is what the
     * tick as a whole could not carry, and channelChargeBestEffortLeftover
     * counts that where the sender calls it. Voice is framed
     * after every reliable channel, so a run of busy ticks can starve it for
     * longer than the ring is deep and the two become the same loss. Counted
     * per channel because that is the only way to see it happen. */
    uint32_t beSent[CHANNEL_COUNT];
    uint32_t beRingDropped[CHANNEL_COUNT];
    uint32_t beBudgetSkipped[CHANNEL_COUNT];
} ChannelMux;

/* Initialise a caller-owned ChannelMux: zero the reliability state and point
 * each channel's ring pointers at that channel's storage with its window /
 * segSize. */
void channelMuxInit(ChannelMux *m);

/* Bytes of caller storage a wide bulk send / receive ring of window segments
 * of segSize bytes takes. */
size_t channelBulkWideSendBytes(uint32_t window, uint32_t segSize);
size_t channelBulkWideRecvBytes(uint32_t window, uint32_t segSize);

/* Move CHANNEL_BULK's send side to a wide ring in storage (at least
 * channelBulkWideSendBytes bytes, suitably aligned, e.g. from malloc).
 * Only while nothing is unacked on the send side; returns false (nothing
 * changed) otherwise, or for a bad size (segSize over CHANNEL_MAX_SEG,
 * window under the built-in one). Bytes waiting in the stream buffer stay
 * and are cut to the new segment size. Turns on the range resend. */
bool channelBulkUseWideSend(ChannelMux *m, void *storage, uint32_t window,
                            uint32_t segSize);

/* Move CHANNEL_BULK's receive side to a wide ring in storage (at least
 * channelBulkWideRecvBytes bytes, suitably aligned). Only while no segment
 * waits in the receive ring; returns false (nothing changed) otherwise, or
 * for a bad size. A peer whose send ring is the built-in one still works:
 * its segments and window are smaller. */
bool channelBulkUseWideRecv(ChannelMux *m, void *storage, uint32_t window,
                            uint32_t segSize);

/* The CHANNEL_BULK send / receive window in segments (96 until a wide ring
 * is attached). */
uint32_t channelBulkSendWindow(const ChannelMux *m);
uint32_t channelBulkRecvWindow(const ChannelMux *m);

/* True when nothing is waiting or unacked on CHANNEL_BULK's send side. */
bool channelBulkSendIdle(const ChannelMux *m);

/* Queue one whole message on a message-flavor channel (0-2). Returns
 * false on a usage error (stream channel, oversized message, bad id) or
 * when the window is full without room for another in-flight segment.
 * CHANNEL_CONTROL is the exception to the second: a message that finds the
 * window full, or other messages already waiting, goes into the backlog
 * behind it and keeps its order, and the send is refused only when the
 * backlog has no room either. */
bool channelSend(ChannelMux *m, uint8_t ch, const uint8_t *msg, uint16_t len);

/* Queue one whole message on the best-effort channel. Never blocks and never
 * signals overflow by failing: if the ring is full, the oldest pending segment
 * is dropped to make room. Returns false only on a usage error (not a
 * best-effort channel, bad id, oversized message). */
/* Read back what became of one best-effort channel's traffic: segments framed
 * onto the wire, segments the ring dropped to make room, and segments a whole
 * tick's frames ran out of packet budget before reaching. Any out pointer may
 * be NULL. A reliable channel or a bad id reports zeroes. */
void channelGetBestEffortStats(const ChannelMux *m, uint8_t ch,
                               uint32_t *outSent, uint32_t *outRingDropped,
                               uint32_t *outBudgetSkipped);

bool channelSendBestEffort(ChannelMux *m, uint8_t ch, const uint8_t *msg,
                           uint16_t len);

/* Append bytes to the stream-flavor channel (3). Returns false on a usage
 * error (a message channel, bad id) or when the pending-byte buffer cannot
 * hold the data. The core splits the stream into segment-sized pieces. */
bool channelStreamSend(ChannelMux *m, uint8_t ch, const uint8_t *data,
                       uint32_t len);

/* Build one channel frame into buf: the pending acks, then as many queued
 * segments as fit under budget. Returns the number of bytes written
 * (>= 2: the two count bytes are always present). */
int channelBuildFrame(ChannelMux *m, uint8_t *buf, int budget);

/* Consume one channel frame. Every field read is bounds-checked against
 * len; a malformed or truncated frame is rejected with a negative return
 * and no over-read. Returns the number of bytes consumed on success. */
int channelRecvFrame(ChannelMux *m, const uint8_t *buf, int len);

/* Pop the next in-order payload from a channel into out (which must hold at
 * least CHANNEL_MAX_SEG bytes). For message channels each pop is one whole
 * message; for the stream channel each pop is the next stream fragment, to
 * be concatenated by the caller. Returns false when nothing is ready. */
bool channelReceive(ChannelMux *m, uint8_t ch, uint8_t *out, uint16_t *outLen);

/* Pop the next available best-effort payload: the lowest buffered seq at or
 * above the delivery cursor, advancing the cursor past any skipped seqs
 * (dropped, never waited on). Returns false when nothing is buffered. */
bool channelReceiveBestEffort(ChannelMux *m, uint8_t ch, uint8_t *out,
                              uint16_t *outLen);

/* Truncate the send side of a channel forward at a game boundary: drop the
 * unacked send tail (ackedSeq = txNext = nextSeq) and clear those ring
 * entries, so the previous game's undelivered segments are never resent. The
 * sequence space stays monotonic — low seqs are not reused, new channelSends
 * continue from nextSeq. On CHANNEL_CONTROL the backlog is emptied as well,
 * as the stream channel's pending bytes are. Returns the post-reset nextSeq,
 * the baseline the peer must adopt with channelResetExpected. */
uint32_t channelResetSend(ChannelMux *m, uint8_t ch);

/* Truncate the receive side of a channel forward to match a peer's send
 * reset: advance expectedSeq to newExpected and discard any buffered segment
 * below it. A straggler with seq < newExpected is then dropped by the
 * existing dedup; a segment already buffered at seq >= newExpected becomes
 * deliverable. newExpected must not rewind — a value at or below the current
 * expectedSeq is a no-op. */
void channelResetExpected(ChannelMux *m, uint8_t ch, uint32_t newExpected);

/* Open a tick: advance the retransmit clock. tick is the current tick; rttMs
 * is the current RTT estimate used to derive the retransmit timeout. Called
 * once per tick, before the tick's frames are built — calling it twice would
 * double-advance the clock. */
void channelTick(ChannelMux *m, uint32_t tick, uint32_t rttMs);

/* Charge each best-effort channel for whatever its frames left behind: add
 * (nextSeq - txNext) to that channel's beBudgetSkipped.
 *
 * Call this after the last frame of a tick, not at the tick boundary. A tick
 * builds several frames, and a segment the first one had no budget for
 * usually goes out on one of the rest, so only what is still pending once the
 * last frame is built was actually lost to the budget. Charging it as a tick
 * opens would instead charge everything the tick itself produced, because the
 * producer runs before the frames do.
 *
 * Only the running send path calls this, so the counter describes a running
 * game. The lobby and map-download carriers leave it alone. */
void channelChargeBestEffortLeftover(ChannelMux *m);

#endif /* CHANNEL_MUX_H */
