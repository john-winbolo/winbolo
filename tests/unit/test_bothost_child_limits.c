/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The parts of the Bot Host child's game side that run
 * with no child process. The limits on the numbers a child sends, the
 * relay's bytes-a-second limit, the IPv4 test of the server's address, and
 * the relay frame codec used by two relays at once (each with its own
 * buffers).
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "../../src/bothost_child/bothost_child.h"
#include "game_limits.h"   /* MAX_TANKS */

/* The status line: each number within its limits, else refused. */
int run_bothost_child_status_limits(void) {
    BotHostChildStatus st;
    char line[160];

    memset(&st, 0, sizeof(st));
    SDL_snprintf(line, sizeof(line), "status 1 1 0 %d %d 0 1", MAX_TANKS,
                 MAX_TANKS);
    UT_ASSERT(botHostChildParseStatus(line, &st));
    UT_ASSERT(st.running && st.connected && !st.refused &&
              st.slots == MAX_TANKS && st.bots == MAX_TANKS &&
              !st.sameServer && st.consentAsking);
    UT_ASSERT(botHostChildParseStatus("status 0 0 0 0 0 0 0\r", &st));
    UT_ASSERT(st.slots == 0 && st.bots == 0 && !st.running);

    /* Slots and bots over the most tanks a game has. */
    SDL_snprintf(line, sizeof(line), "status 1 1 0 %d 0 0 0", MAX_TANKS + 1);
    UT_ASSERT(!botHostChildParseStatus(line, &st));
    SDL_snprintf(line, sizeof(line), "status 1 1 0 0 %d 0 0", MAX_TANKS + 1);
    UT_ASSERT(!botHostChildParseStatus(line, &st));
    /* A number sscanf("%d") would have wrapped or taken in part. */
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 4294967300 0 0 0",
                                       &st));
    UT_ASSERT(!botHostChildParseStatus(
        "status 1 1 0 99999999999999999999999 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 -1 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 2 -3 0 0", &st));
    /* A flag that is not 0 or 1. */
    UT_ASSERT(!botHostChildParseStatus("status 2 1 0 2 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 2 0 7 0", &st));
    /* Too few, too many, or text in place of a number. */
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 2 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 2 0 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 x 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("status 1 1 0 2x 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("status1 1 0 2 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("statusX 1 1 0 2 0 0 0", &st));
    UT_ASSERT(!botHostChildParseStatus("", &st));
    return 0;
}

/* The hello line: the protocol and its flags within their limits. */
int run_bothost_child_hello_limits(void) {
    int proto = -1;
    bool official = true, fullMap = true, table = true;
    char line[160];

    botHostChildFormatHello(BOT_HOST_CHILD_PROTOCOL, false, true, true, line,
                            sizeof(line));
    UT_ASSERT(botHostChildParseHello(line, &proto, &official, &fullMap,
                                     &table));
    UT_ASSERT(proto == BOT_HOST_CHILD_PROTOCOL && !official && fullMap &&
              table);
    /* The older forms still read. */
    UT_ASSERT(botHostChildParseHello("hello 1 official=1", &proto, &official,
                                     &fullMap, &table));
    UT_ASSERT(proto == 1 && official && !fullMap && !table);
    UT_ASSERT(botHostChildParseHello("hello 2 official=0 fullmap=1", &proto,
                                     &official, &fullMap, &table));
    UT_ASSERT(proto == 2 && !official && fullMap && !table);
    /* A later protocol may add fields: text after the last field read is
     * left alone. */
    UT_ASSERT(botHostChildParseHello("hello 4 official=0 fullmap=0 table=1 "
                                     "extra=9", &proto, &official, &fullMap,
                                     &table));
    UT_ASSERT(proto == 4 && table);

    /* Out of range. */
    SDL_snprintf(line, sizeof(line), "hello %d official=0",
                 BOT_HOST_CHILD_PROTOCOL_MAX + 1);
    UT_ASSERT(!botHostChildParseHello(line, &proto, &official, &fullMap,
                                      &table));
    UT_ASSERT(!botHostChildParseHello("hello -1 official=0", &proto,
                                      &official, &fullMap, &table));
    UT_ASSERT(!botHostChildParseHello("hello 99999999999999999999 "
                                      "official=0", &proto, &official,
                                      &fullMap, &table));
    UT_ASSERT(!botHostChildParseHello("hello 4 official=2", &proto,
                                      &official, &fullMap, &table));
    UT_ASSERT(!botHostChildParseHello("hello 4 official=0 fullmap=5", &proto,
                                      &official, &fullMap, &table));
    UT_ASSERT(!botHostChildParseHello("hello 4 official=0 fullmap=0 "
                                      "table=-1", &proto, &official,
                                      &fullMap, &table));
    /* Not a hello. */
    UT_ASSERT(!botHostChildParseHello("hello 4", &proto, &official,
                                      &fullMap, &table));
    UT_ASSERT(!botHostChildParseHello("hello x official=0", &proto,
                                      &official, &fullMap, &table));
    UT_ASSERT(!botHostChildParseHello("status 1 1 0 4 0 0 0", &proto,
                                      &official, &fullMap, &table));
    UT_ASSERT(!botHostChildParseHello(NULL, &proto, &official, &fullMap,
                                      &table));
    return 0;
}

/* The relay's bytes-a-second limit. */
int run_bothost_child_relay_rate(void) {
    BotHostRelayRate a, b;
    const uint32_t max = 10000u;

    botHostRelayRateInit(&a);
    botHostRelayRateInit(&b);
    /* Up to the limit in one second, then nothing more. */
    UT_ASSERT(botHostRelayRateTake(&a, 5000u, 6000u, max));
    UT_ASSERT(botHostRelayRateTake(&a, 5500u, 4000u, max));
    UT_ASSERT(!botHostRelayRateTake(&a, 5999u, 1u, max));
    /* A datagram refused is not counted. */
    UT_ASSERT(a.windowBytes == max);
    /* The next second starts at 0. */
    UT_ASSERT(botHostRelayRateTake(&a, 6000u, 8000u, max));
    UT_ASSERT(!botHostRelayRateTake(&a, 6100u, 2001u, max));
    UT_ASSERT(botHostRelayRateTake(&a, 6100u, 2000u, max));
    /* One datagram larger than the limit is never sent. */
    UT_ASSERT(!botHostRelayRateTake(&b, 0u, max + 1u, max));
    /* Two relays (two counts) do not share their bytes. */
    UT_ASSERT(botHostRelayRateTake(&b, 6100u, max, max));
    UT_ASSERT(!botHostRelayRateTake(&a, 6200u, 1u, max));
    /* The clock wraps at 2^32 ms. */
    botHostRelayRateInit(&a);
    UT_ASSERT(botHostRelayRateTake(&a, 0xFFFFFF00u, max, max));
    UT_ASSERT(!botHostRelayRateTake(&a, 0xFFFFFFFFu, 1u, max));
    UT_ASSERT(botHostRelayRateTake(&a, 0x00000300u, 1u, max));
    /* The real limit is above what 16 bots send at most: one input
     * datagram (at most 1232 bytes) each game tick (100 a second). */
    UT_ASSERT(BOT_HOST_RELAY_MAX_BYTES_PER_SEC > 16u * 100u * 1232u);
    return 0;
}

/* The server's address: only dotted IPv4 goes to the relay. */
int run_bothost_child_ipv4_only(void) {
    UT_ASSERT(botHostChildHostIsIpv4("127.0.0.1"));
    UT_ASSERT(botHostChildHostIsIpv4("192.0.2.255"));
    UT_ASSERT(botHostChildHostIsIpv4("0.0.0.0"));
    UT_ASSERT(!botHostChildHostIsIpv4("::1"));
    UT_ASSERT(!botHostChildHostIsIpv4("2001:db8::1"));
    UT_ASSERT(!botHostChildHostIsIpv4("::ffff:127.0.0.1"));
    UT_ASSERT(!botHostChildHostIsIpv4("example.com"));
    UT_ASSERT(!botHostChildHostIsIpv4("256.0.0.1"));
    UT_ASSERT(!botHostChildHostIsIpv4("1.2.3"));
    UT_ASSERT(!botHostChildHostIsIpv4("1.2.3.4.5"));
    UT_ASSERT(!botHostChildHostIsIpv4("1.2.3.4 "));
    UT_ASSERT(!botHostChildHostIsIpv4("1..3.4"));
    UT_ASSERT(!botHostChildHostIsIpv4("0001.2.3.4"));
    UT_ASSERT(!botHostChildHostIsIpv4(""));
    UT_ASSERT(!botHostChildHostIsIpv4(NULL));
    /* The relay refuses what it cannot use: no child, and no relay. */
    UT_ASSERT(botHostRelayStart(NULL, "127.0.0.1", 27500) == NULL);
    UT_ASSERT(!botHostRelayRunning(NULL));
    UT_ASSERT(botHostRelayOverLimit(NULL) == 0ul);
    return 0;
}

/* The frame codec with the frames of two relays made and read in turns,
 * each in its own buffers (as each relay now has its own): neither changes
 * the other's. */
int run_bothost_child_two_relays_frames(void) {
    static uint8_t frameA[BOT_HOST_RELAY_MAX_FRAME];
    static uint8_t frameB[BOT_HOST_RELAY_MAX_FRAME];
    uint8_t dataA[300], dataB[BOT_HOST_RELAY_MAX_DATAGRAM];
    uint8_t type, sock;
    uint16_t len;
    uint32_t ip;
    uint16_t port;
    const uint8_t *data;
    size_t n, fa, fb;

    memset(dataA, 0xA5, sizeof(dataA));
    memset(dataB, 0x5A, sizeof(dataB));
    fa = botHostRelayEncode(BOT_HOST_RELAY_RECV, 3, 0x0100007Fu, 0x6B6Bu,
                            dataA, sizeof(dataA), frameA, sizeof(frameA));
    fb = botHostRelayEncode(BOT_HOST_RELAY_SEND, 7, 0x0200000Au, 0x1234u,
                            dataB, sizeof(dataB), frameB, sizeof(frameB));
    UT_ASSERT(fa == BOT_HOST_RELAY_HDR + BOT_HOST_RELAY_ADDR + sizeof(dataA));
    UT_ASSERT(fb == BOT_HOST_RELAY_MAX_FRAME);

    UT_ASSERT(botHostRelayParseHeader(frameA, &type, &sock, &len));
    UT_ASSERT(type == BOT_HOST_RELAY_RECV && sock == 3);
    UT_ASSERT(botHostRelayParseBody(frameA + BOT_HOST_RELAY_HDR, len, &ip,
                                    &port, &data, &n));
    UT_ASSERT(ip == 0x0100007Fu && port == 0x6B6Bu && n == sizeof(dataA));
    UT_ASSERT(memcmp(data, dataA, n) == 0);

    UT_ASSERT(botHostRelayParseHeader(frameB, &type, &sock, &len));
    UT_ASSERT(type == BOT_HOST_RELAY_SEND && sock == 7);
    UT_ASSERT(botHostRelayParseBody(frameB + BOT_HOST_RELAY_HDR, len, &ip,
                                    &port, &data, &n));
    UT_ASSERT(ip == 0x0200000Au && port == 0x1234u && n == sizeof(dataB));
    UT_ASSERT(memcmp(data, dataB, n) == 0);
    /* The first frame is as it was after the second was made. */
    UT_ASSERT(botHostRelayParseHeader(frameA, &type, &sock, &len));
    UT_ASSERT(type == BOT_HOST_RELAY_RECV && sock == 3 &&
              len == BOT_HOST_RELAY_ADDR + sizeof(dataA));
    UT_ASSERT(frameA[BOT_HOST_RELAY_HDR + BOT_HOST_RELAY_ADDR] == 0xA5);
    return 0;
}

/* The client's frame time to its child: the "frame" line is read only
 * whole and in range, and the game sends a new one at most once a second
 * and only when it moved by a meaningful step. */
int run_bothost_child_frame_line(void) {
    int us = -1;
    char line[64];
    UT_ASSERT(botHostChildParseFrameLine("frame 0", &us) && us == 0);
    UT_ASSERT(botHostChildParseFrameLine("frame 4321", &us) && us == 4321);
    UT_ASSERT(botHostChildParseFrameLine("frame 4321\r", &us) && us == 4321);
    SDL_snprintf(line, sizeof(line), "frame %d", BOT_HOST_CHILD_FRAME_US_MAX);
    UT_ASSERT(botHostChildParseFrameLine(line, &us) &&
              us == BOT_HOST_CHILD_FRAME_US_MAX);
    SDL_snprintf(line, sizeof(line), "frame %d",
                 BOT_HOST_CHILD_FRAME_US_MAX + 1);
    UT_ASSERT(!botHostChildParseFrameLine(line, &us));
    UT_ASSERT(!botHostChildParseFrameLine("frame -1", &us));
    UT_ASSERT(!botHostChildParseFrameLine("frame", &us));
    UT_ASSERT(!botHostChildParseFrameLine("frame x", &us));
    UT_ASSERT(!botHostChildParseFrameLine("frame 12 34", &us));
    UT_ASSERT(!botHostChildParseFrameLine("frames 12", &us));
    UT_ASSERT(!botHostChildParseFrameLine("frame 99999999999999999999", &us));
    UT_ASSERT(!botHostChildParseFrameLine("reserve 10", &us));
    UT_ASSERT(!botHostChildParseFrameLine(NULL, &us));

    /* The first one at once. */
    UT_ASSERT(botHostChildFrameSendDue(false, 0, 0u, 5000, 10u));
    /* Not twice in a second, however far it moved. */
    UT_ASSERT(!botHostChildFrameSendDue(true, 5000, 1000u, 20000, 1999u));
    UT_ASSERT(botHostChildFrameSendDue(true, 5000, 1000u, 20000, 2000u));
    /* A tenth of the last value, or 250 us, is the least step. */
    UT_ASSERT(!botHostChildFrameSendDue(true, 5000, 1000u, 5499, 5000u));
    UT_ASSERT(botHostChildFrameSendDue(true, 5000, 1000u, 5500, 5000u));
    UT_ASSERT(botHostChildFrameSendDue(true, 5000, 1000u, 4500, 5000u));
    UT_ASSERT(!botHostChildFrameSendDue(true, 1000, 1000u, 1249, 5000u));
    UT_ASSERT(botHostChildFrameSendDue(true, 1000, 1000u, 1250, 5000u));
    /* The 32-bit time wraps. */
    UT_ASSERT(!botHostChildFrameSendDue(true, 5000, 0xFFFFFF00u, 9000,
                                        0x00000010u));
    UT_ASSERT(botHostChildFrameSendDue(true, 5000, 0xFFFFFF00u, 9000,
                                       0xFFFFFF00u + 1000u));
    return 0;
}

/* The bots' brain to the child: the line carries only a printable name
 * that fits; the child reads back what was sent. */
int run_bothost_child_brain_line(void) {
    char line[128], name[64];
    char longName[80];
    UT_ASSERT(botHostChildFormatBrainLine("GoalHunter", line, sizeof(line)));
    UT_ASSERT(strcmp(line, "brain GoalHunter") == 0);
    UT_ASSERT(botHostChildParseBrainLine(line, name, sizeof(name)));
    UT_ASSERT(strcmp(name, "GoalHunter") == 0);
    UT_ASSERT(botHostChildParseBrainLine("brain GoalHunter\r", name,
                                         sizeof(name)) &&
              strcmp(name, "GoalHunter") == 0);
    /* No name: no bot named one. */
    UT_ASSERT(botHostChildFormatBrainLine("", line, sizeof(line)));
    UT_ASSERT(botHostChildParseBrainLine(line, name, sizeof(name)) &&
              name[0] == '\0');
    /* A name that would split the line, or not fit, is refused. */
    UT_ASSERT(!botHostChildFormatBrainLine("Goal\nquit", line, sizeof(line)));
    UT_ASSERT(!botHostChildParseBrainLine("brain Goal\x01", name,
                                          sizeof(name)));
    memset(longName, 'a', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = '\0';
    UT_ASSERT(!botHostChildFormatBrainLine(longName, line, sizeof(line)));
    SDL_snprintf(line, sizeof(line), "brain %s", longName);
    UT_ASSERT(!botHostChildParseBrainLine(line, name, sizeof(name)));
    UT_ASSERT(!botHostChildParseBrainLine("brainGoalHunter", name,
                                          sizeof(name)));
    UT_ASSERT(!botHostChildParseBrainLine("frame 10", name, sizeof(name)));
    UT_ASSERT(!botHostChildFormatBrainLine("GoalHunter", line, 8));
    return 0;
}
