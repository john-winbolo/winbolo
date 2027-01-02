/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The log viewer's text dump (src/logviewer/lv_dump.c).
 *
 * A short round is recorded through the replay harness and dumped around one
 * tick with the production decoder. The text must have the header, the
 * round's tank and the mark on the tick asked for. A tick the round does not
 * hold must be refused, and with no tick the dump is the event list alone.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv_dump.h"
#include "replay_harness.h"
#include "global.h"         /* BYTE, for log.h */
#include "input_packet.h"   /* PING_KIND_* */
#include "log.h"            /* logAddEvent, log_Ping */
#include "slow_tick_record.h" /* log_SlowTick payload */
#include "pause_record.h"     /* log_Pause and log_Resume payloads */
#include "pause_state.h"      /* SIM_PAUSE_REASON_*, SIM_PAUSE_WHO_* */
#include "lv_pause_line.h"    /* the events panel line of a pause record */
#include "lv_spec_stall.h"    /* the spectator host's stall and wait choices */
#include "test_harness.h"

/* The whole dump file as one string, or NULL. The caller frees it. */
static char *lvdReadAll(const char *path) {
    FILE *f = fopen(path, "rb");
    long  sz;
    char *text;

    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    text = (char *) malloc((size_t) sz + 1);
    if (text != NULL) {
        size_t got = fread(text, 1, (size_t) sz, f);
        text[got] = '\0';
    }
    fclose(f);
    return text;
}

int run_lv_dump_recorded_round(void) {
    ReplayHarness h;
    LvDumpOptions o;
    char          outPath[300];
    char          mark[64];
    char         *text = NULL;
    uint32_t      endTick = 0;
    uint32_t      tick = 0;
    bool          recorded;
    int           atTick = -1;
    int           atStart = -1;
    char         *start = NULL;
    int           pastEnd = -1;
    int           eventsOnly = -1;
    char         *events = NULL;

    memset(&h, 0, sizeof(h));
    recorded = replayHarnessStartRecording(&h, "lv_dump", "Tester");
    if (recorded) {
        replayHarnessTick(&h, 600);
        endTick  = replayHarnessServerTick(&h);
        recorded = replayHarnessStopRecording(&h);
    }
    if (recorded) {
        snprintf(outPath, sizeof(outPath), "%s.dump.txt", h.path);
        remove(outPath);

        /* An even tick well inside the round: playback steps two server
           ticks at a time from the round's first, which is even here. */
        tick = (endTick / 2u) & ~1u;
        memset(&o, 0, sizeof(o));
        o.logPath  = h.path;
        o.haveTick = 1;
        o.tick     = tick;
        o.span     = 20;
        atTick     = lvDumpRun(&o);   /* outPath NULL: <log>.dump.txt */
        text       = lvdReadAll(outPath);

        /* The round's first steps, where the join and the first placing
           are: the middle of a quiet round holds no log records. */
        o.tick  = 2;
        o.span  = 2;
        atStart = lvDumpRun(&o);
        start   = lvdReadAll(outPath);
        o.span  = 20;

        o.tick  = endTick + 100000u;
        pastEnd = lvDumpRun(&o);

        o.haveTick = 0;
        eventsOnly = lvDumpRun(&o);
        events     = lvdReadAll(outPath);
        remove(outPath);
    }
    replayHarnessStop(&h);
    UT_ASSERT_MSG(recorded, "the round could not be recorded");

    UT_ASSERT_MSG(atTick == LV_DUMP_OK, "the dump at tick %u failed with %d",
                  (unsigned) tick, atTick);
    UT_ASSERT_MSG(text != NULL, "the dump wrote no file beside the log");
    UT_ASSERT_MSG(strstr(text, "\nlog format_version=") != NULL,
                  "the dump has no header line");
    UT_ASSERT_MSG(strstr(text, "log server_ticks=1 ") != NULL,
                  "the dump does not say the recording has server ticks");
    UT_ASSERT_MSG(strstr(text, "\ndump mode=window ") != NULL,
                  "the dump does not state its window");
    UT_ASSERT_MSG(strstr(text, "\ntank tick=") != NULL, "the dump has no tank line");
    UT_ASSERT_MSG(strstr(text, "name=\"Tester\"") != NULL,
                  "the dump does not name the round's player");
    snprintf(mark, sizeof(mark), "\n==== TICK %u ====", (unsigned) tick);
    UT_ASSERT_MSG(strstr(text, mark) != NULL, "the dump does not mark tick %u",
                  (unsigned) tick);
    snprintf(mark, sizeof(mark), "\nstep tick=%u ", (unsigned) tick);
    UT_ASSERT_MSG(strstr(text, mark) != NULL, "the dump has no step at tick %u",
                  (unsigned) tick);
    /* 20 ticks each side: the step 22 ticks before must not be there. */
    snprintf(mark, sizeof(mark), "\nstep tick=%u ", (unsigned) (tick - 22u));
    UT_ASSERT_MSG(strstr(text, mark) == NULL, "the dump goes past its span");
    free(text);

    UT_ASSERT_MSG(atStart == LV_DUMP_OK, "the dump at the round's start failed with %d",
                  atStart);
    UT_ASSERT_MSG(start != NULL, "the dump at the round's start wrote no file");
    UT_ASSERT_MSG(strstr(start, "\nrec tick=") != NULL,
                  "the dump at the round's start has no record line");
    free(start);

    UT_ASSERT_MSG(pastEnd == LV_DUMP_ERR_TICK,
                  "a tick past the round's end gave %d, not the tick error", pastEnd);

    UT_ASSERT_MSG(eventsOnly == LV_DUMP_OK, "the events dump failed with %d", eventsOnly);
    UT_ASSERT_MSG(events != NULL, "the events dump wrote no file");
    UT_ASSERT_MSG(strstr(events, "\ndump mode=events") != NULL,
                  "the events dump does not state its mode");
    UT_ASSERT_MSG(strstr(events, "\nstep tick=") == NULL,
                  "the events dump holds steps");
    UT_ASSERT_MSG(strstr(events, "\nend ms=") != NULL, "the events dump has no end line");
    free(events);

    /* A number that does not fit 32 bits is refused, not cut down to some
       other tick; and a path too long for its buffer is refused, not cut
       short to name some other file. Both stop before any log is opened. */
    {
        static char   longPath[FILENAME_MAX + 64];
        char         *tooBig[]   = { "viewer", "-dump", "none.wbv", "-tick", "4294967297" };
        char         *bigRound[] = { "viewer", "-dump", "none.wbv", "-round", "2147483648" };
        LvDumpOptions longOpts;

        UT_ASSERT_MSG(lvDumpMain(5, tooBig) == LV_DUMP_ERR_ARGS,
                      "a tick over 32 bits was taken");
        UT_ASSERT_MSG(lvDumpMain(5, bigRound) == LV_DUMP_ERR_ARGS,
                      "a round over 31 bits was taken");
        memset(longPath, 'a', sizeof(longPath) - 1);
        longPath[sizeof(longPath) - 1] = '\0';
        memset(&longOpts, 0, sizeof(longOpts));
        longOpts.logPath = longPath;
        UT_ASSERT_MSG(lvDumpRun(&longOpts) == LV_DUMP_ERR_ARGS,
                      "a log path too long for its buffer was taken");
    }
    return 0;
}

/* Two pings written into a recorded round as the server writes them, then
   the viewer's own decoder over the file. Each record comes out whole, with
   its sender, its kind and its place, and each is an event of the chat kind
   at the map square of its place. (The line of the event is the game's text
   for the kind of ping; the unit tests load no language, so the text is not
   looked at here. lv_ping_marker has the kind's text and picture.) */
int run_lv_dump_ping(void) {
    ReplayHarness h;
    LvDumpOptions o;
    char          outPath[300];
    char         *text = NULL;
    const char   *first, *second;
    uint32_t      endTick = 0;
    bool          recorded;
    int           rc = -1;
    /* 256 to a map square: squares (100, 90) and (61, 142). Every byte is
       its own, so a swap or a cut shows. */
    const uint16_t ax = 0x6425, ay = 0x5AC9;
    const uint16_t bx = 0x3D05, by = 0x8EFA;

    memset(&h, 0, sizeof(h));
    recorded = replayHarnessStartRecording(&h, "lv_dump_ping", "Tester");
    if (recorded) {
        replayHarnessTick(&h, 200);
        /* The call the server's dispatcher makes for a ping. */
        logAddEvent(log_Ping, 0, PING_KIND_ATTACK, (BYTE)(ax >> 8), (BYTE)(ax & 0xFF), ay, NULL);
        replayHarnessTick(&h, 200);
        logAddEvent(log_Ping, 0, PING_KIND_ON_MY_WAY, (BYTE)(bx >> 8), (BYTE)(bx & 0xFF), by, NULL);
        replayHarnessTick(&h, 200);
        endTick  = replayHarnessServerTick(&h);
        recorded = replayHarnessStopRecording(&h);
    }
    if (recorded) {
        snprintf(outPath, sizeof(outPath), "%s.dump.txt", h.path);
        remove(outPath);
        /* The whole round as one window, so the records are listed too. */
        memset(&o, 0, sizeof(o));
        o.logPath  = h.path;
        o.haveTick = 1;
        o.tick     = (endTick / 2u) & ~1u;
        o.span     = (int)endTick;
        rc         = lvDumpRun(&o);
        text       = lvdReadAll(outPath);
        remove(outPath);
    }
    replayHarnessStop(&h);
    UT_ASSERT_MSG(recorded, "the round could not be recorded");
    UT_ASSERT_MSG(rc == LV_DUMP_OK, "the dump failed with %d", rc);
    UT_ASSERT_MSG(text != NULL, "the dump wrote no file");
    UT_ASSERT(PING_KIND_ATTACK == 3 && PING_KIND_ON_MY_WAY == 4);
    /* The records: sender 00, kind, x, y. */
    UT_ASSERT_MSG(strstr(text, " bytes=000364255AC9\n") != NULL,
                  "the attack ping's record is not whole in the decoder");
    UT_ASSERT_MSG(strstr(text, " bytes=00043D058EFA\n") != NULL,
                  "the on-my-way ping's record is not whole in the decoder");
    /* The events, each at its map square, in the order they were sent. */
    first  = strstr(text, " kind=chat x=100 y=90 text=");
    second = strstr(text, " kind=chat x=61 y=142 text=");
    UT_ASSERT_MSG(first != NULL, "the attack ping is not an event at its place");
    UT_ASSERT_MSG(second != NULL, "the on-my-way ping is not an event at its place");
    UT_ASSERT(first < second);
    free(text);
    return 0;
}

/* A log_SlowTick record written into a recorded round as the server writes
   it, then the dump. The record's line has its name and every field, and
   its events panel line is of the overrun kind. */
int run_lv_dump_slow_tick(void) {
    ReplayHarness h;
    LvDumpOptions o;
    SlowTickRecord rec;
    SlowTickParts  parts;
    uint8_t        payload[SLOW_TICK_RECORD_BYTES];
    char           outPath[300];
    char          *text = NULL;
    uint32_t       endTick = 0;
    bool           recorded;
    int            len;
    int            rc = -1;

    memset(&parts, 0, sizeof(parts));
    parts.netRecv   = 1.0;
    parts.lockWait  = 0.5;
    parts.bots      = 4.0;
    parts.sim       = 2.0;
    parts.scenario  = 0.3;
    parts.recording = 50.0;
    parts.netSend   = 0.7;
    /* Long and late: 61.2 ms of its own, 95 ms after the start of the frame
       before, 92 ms after its end. */
    slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG | SLOW_TICK_FLAG_LATE, 30498u,
                       61.2, 95.0, 92.0, &parts);
    len = slowTickRecordEncode(&rec, payload, (int)sizeof(payload));
    UT_ASSERT(len == SLOW_TICK_RECORD_BYTES);

    memset(&h, 0, sizeof(h));
    recorded = replayHarnessStartRecording(&h, "lv_dump_slow_tick", "Tester");
    if (recorded) {
        replayHarnessTick(&h, 200);
        logAddEvent(log_SlowTick, 0, 0, 0, 0, (unsigned short)len, (char *)payload);
        replayHarnessTick(&h, 200);
        endTick  = replayHarnessServerTick(&h);
        recorded = replayHarnessStopRecording(&h);
    }
    if (recorded) {
        snprintf(outPath, sizeof(outPath), "%s.dump.txt", h.path);
        remove(outPath);
        memset(&o, 0, sizeof(o));
        o.logPath  = h.path;
        o.haveTick = 1;
        o.tick     = (endTick / 2u) & ~1u;
        o.span     = (int)endTick;
        rc         = lvDumpRun(&o);
        text       = lvdReadAll(outPath);
        remove(outPath);
    }
    replayHarnessStop(&h);
    UT_ASSERT_MSG(recorded, "the round could not be recorded");
    UT_ASSERT_MSG(rc == LV_DUMP_OK, "the dump failed with %d", rc);
    UT_ASSERT_MSG(text != NULL, "the dump wrote no file");
    /* Every field, in tenths of a ms; the size is the late start: 95 less
       the 20 ms slot. */
    UT_ASSERT_MSG(strstr(text, " kind=SlowTick code=75") != NULL,
                  "the record has no name in the dump");
    UT_ASSERT_MSG(strstr(text, " version=1 long=1 late=1 server_tick=30498 total=612"
                               " gap=950 pause=920 net_recv=10 lock_wait=5 bots=40"
                               " sim=20 scenario=3 recording=500 net_send=7 other=27"
                               " size_ms=75 bytes=") != NULL,
                  "the record's fields are not in the dump");
    UT_ASSERT_MSG(strstr(text, "event ") != NULL && strstr(text, " kind=overrun") != NULL,
                  "the record's line is not of the overrun kind");
    free(text);
    return 0;
}

/* A bot pause from slot 0 and its end from the console, recorded as the
 * server writes them, then the dump: each record's line has its name and
 * fields, and the records give events panel lines of the game kind. The unit
 * tests load no language, so the text of a line is checked through the
 * choice of line and its arguments (lv_pause_line.h): a resume after 92000 ms
 * by a player names the player and "1:32", one from the console has its own
 * line, and a reason the viewer does not know gets the plain line. */
int run_lv_pause_event_lines(void) {
    ReplayHarness h;
    LvDumpOptions o;
    PauseRecord   rec;
    MessageArgs   args;
    langid        id;
    char          outPath[300];
    char          len[LANG_MSGARG_STRING_LEN];
    char         *text = NULL;
    uint32_t      endTick = 0;
    bool          recorded;
    int           rc = -1;

    memset(&h, 0, sizeof(h));
    recorded = replayHarnessStartRecording(&h, "lv_pause_lines", "Tester");
    if (recorded) {
        replayHarnessTick(&h, 20);
        serverSimSetManualPause(h.sim, SIM_PAUSE_BOTS, true, 0);
        replayHarnessTick(&h, 20);
        serverSimSetManualPause(h.sim, SIM_PAUSE_BOTS, false, SIM_PAUSE_WHO_CONSOLE);
        replayHarnessTick(&h, 20);
        endTick  = replayHarnessServerTick(&h);
        recorded = replayHarnessStopRecording(&h);
    }
    if (recorded) {
        snprintf(outPath, sizeof(outPath), "%s.dump.txt", h.path);
        remove(outPath);
        memset(&o, 0, sizeof(o));
        o.logPath  = h.path;
        o.haveTick = 1;
        o.tick     = (endTick / 2u) & ~1u;
        o.span     = (int)endTick;
        rc         = lvDumpRun(&o);
        text       = lvdReadAll(outPath);
        remove(outPath);
    }
    replayHarnessStop(&h);
    UT_ASSERT_MSG(recorded, "the round could not be recorded");
    UT_ASSERT_MSG(rc == LV_DUMP_OK, "the dump failed with %d", rc);
    UT_ASSERT_MSG(text != NULL, "the dump wrote no file");
    UT_ASSERT_MSG(strstr(text, " kind=Pause code=76 len=3 target=0 who=0 reason=1 bytes=") != NULL,
                  "the log_Pause line is not in the dump");
    UT_ASSERT_MSG(strstr(text, " kind=Resume code=77 len=7 target=0 who=254 reason=1 length_ms=") != NULL,
                  "the log_Resume line is not in the dump");
    UT_ASSERT_MSG(strstr(text, " kind=PlayerAccount code=78 len=2 slot=0 flags=0x00"
                               " signed_in=0 steam=0 bot=0") != NULL,
                  "the player's log_PlayerAccount line is not in the dump");
    UT_ASSERT_MSG(strstr(text, "event ") != NULL && strstr(text, " kind=game") != NULL,
                  "the records gave no events panel line of the game kind");
    free(text);

    /* A resume of the game by a player after 92000 ms. */
    memset(&rec, 0, sizeof(rec));
    rec.target   = PAUSE_RECORD_TARGET_GAME;
    rec.who      = 3;
    rec.reason   = SIM_PAUSE_REASON_MANUAL;
    rec.lengthMs = 92000u;
    id = lvPauseLineChoose(&rec, true, "Alice", &args);
    UT_ASSERT_MSG(id == STR_LV_RESUME_GAME_BY, "resume by a player: line %u", (unsigned)id);
    UT_ASSERT_MSG(strcmp(args.string1, "1:32") == 0, "length '%s' (want 1:32)", args.string1);
    UT_ASSERT_MSG(strcmp(args.playerName, "Alice") == 0, "player '%s'", args.playerName);

    /* A pause of the AI players from the console. */
    rec.target = PAUSE_RECORD_TARGET_BOTS;
    rec.who    = SIM_PAUSE_WHO_CONSOLE;
    id = lvPauseLineChoose(&rec, false, NULL, &args);
    UT_ASSERT_MSG(id == STR_LV_PAUSE_AI_CONSOLE, "pause from the console: line %u",
                  (unsigned)id);

    /* A reason the viewer does not know: the plain lines, with the length. */
    rec.target = PAUSE_RECORD_TARGET_GAME;
    rec.who    = SIM_PAUSE_WHO_NONE;
    rec.reason = 99;
    id = lvPauseLineChoose(&rec, true, NULL, &args);
    UT_ASSERT_MSG(id == STR_LV_RESUME_GAME, "unknown reason, resume: line %u", (unsigned)id);
    UT_ASSERT_MSG(strcmp(args.string1, "1:32") == 0, "length '%s' (want 1:32)", args.string1);
    id = lvPauseLineChoose(&rec, false, NULL, &args);
    UT_ASSERT_MSG(id == STR_LV_PAUSE_GAME, "unknown reason, pause: line %u", (unsigned)id);

    /* From one hour, the hours go in front. */
    lvPauseFormatLength(3727000u, len, sizeof(len));
    UT_ASSERT_MSG(strcmp(len, "1:02:07") == 0, "length '%s' (want 1:02:07)", len);
    return 0;
}

/* The lines of a player's own pause: by a player, ended by a player, from
 * the console, by nobody when its game ended, at the time limit and when
 * the pauser left. Each resume carries its length. */
int run_lv_pause_line_player(void) {
    PauseRecord rec;
    MessageArgs args;
    langid      id;

    memset(&rec, 0, sizeof(rec));
    rec.target   = PAUSE_RECORD_TARGET_GAME;
    rec.who      = 2;
    rec.reason   = SIM_PAUSE_REASON_PLAYER;
    rec.lengthMs = 75000u;

    id = lvPauseLineChoose(&rec, false, "Bob", &args);
    UT_ASSERT_MSG(id == STR_LV_PAUSE_GAME_BY, "pause by a player: line %u", (unsigned)id);
    UT_ASSERT_MSG(strcmp(args.playerName, "Bob") == 0, "player '%s'", args.playerName);

    id = lvPauseLineChoose(&rec, true, "Bob", &args);
    UT_ASSERT_MSG(id == STR_LV_RESUME_GAME_BY, "resume by a player: line %u", (unsigned)id);
    UT_ASSERT_MSG(strcmp(args.playerName, "Bob") == 0, "player '%s'", args.playerName);
    UT_ASSERT_MSG(strcmp(args.string1, "1:15") == 0, "length '%s' (want 1:15)", args.string1);

    rec.who = SIM_PAUSE_WHO_CONSOLE;
    id = lvPauseLineChoose(&rec, true, NULL, &args);
    UT_ASSERT_MSG(id == STR_LV_RESUME_GAME_CONSOLE, "resume from the console: line %u",
                  (unsigned)id);
    UT_ASSERT(strcmp(args.string1, "1:15") == 0);

    rec.who = SIM_PAUSE_WHO_NONE;
    id = lvPauseLineChoose(&rec, true, NULL, &args);
    UT_ASSERT_MSG(id == STR_LV_RESUME_GAME, "resume by nobody: line %u", (unsigned)id);
    UT_ASSERT(strcmp(args.string1, "1:15") == 0);

    rec.reason = SIM_PAUSE_REASON_TIME_LIMIT;
    id = lvPauseLineChoose(&rec, true, NULL, &args);
    UT_ASSERT_MSG(id == STR_LV_RESUME_GAME_TIME_LIMIT, "time limit: line %u", (unsigned)id);
    UT_ASSERT(strcmp(args.string1, "1:15") == 0);

    rec.reason = SIM_PAUSE_REASON_PAUSER_LEFT;
    id = lvPauseLineChoose(&rec, true, NULL, &args);
    UT_ASSERT_MSG(id == STR_LV_RESUME_GAME_PAUSER_LEFT, "pauser left: line %u", (unsigned)id);
    UT_ASSERT(strcmp(args.string1, "1:15") == 0);
    return 0;
}

/* The spectator host's stalled-feed decision (lv_spec_stall.h): silence for
 * longer than the limit is a stall, and anything arriving (a record, a new
 * countdown value, a pause state the server repeats while the game is
 * paused) starts the wait again. */
int run_lv_spec_feed_stalled(void) {
    const uint32_t limit = 8000u;
    uint32_t last = 1000u;

    /* Not stalled at the limit, stalled past it. */
    UT_ASSERT(!lvSpecFeedStalled(1000u + limit, &last, false, limit));
    UT_ASSERT(lvSpecFeedStalled(1000u + limit + 1u, &last, false, limit));

    /* Progress restarts the wait. */
    last = 0u;
    UT_ASSERT(!lvSpecFeedStalled(7000u, &last, true, limit));
    UT_ASSERT(last == 7000u);
    UT_ASSERT(!lvSpecFeedStalled(7000u + limit, &last, false, limit));
    UT_ASSERT(lvSpecFeedStalled(7000u + limit + 1u, &last, false, limit));

    /* Progress every 2 seconds for an hour (a long pause with its repeated
     * pause state) is never a stall. */
    last = 0u;
    for (uint32_t t = 2000u; t <= 3600000u; t += 2000u) {
        UT_ASSERT_MSG(!lvSpecFeedStalled(t, &last, true, limit),
                      "stalled at %u ms with progress", (unsigned)t);
    }
    return 0;
}

/* The centre message while a spectator waits for its seed
 * (lv_spec_stall.h): a lost connection first, then a countdown, then the
 * pause line when the game is paused, else "connecting". */
int run_lv_spec_wait_message(void) {
    langid id = 0;

    UT_ASSERT(lvSpecWaitChoose(false, false, SIM_PAUSE_FLAG_GAME,
                               SIM_PAUSE_REASON_NO_HUMANS, &id) ==
              LV_SPEC_WAIT_PAUSED);
    UT_ASSERT_MSG(id == STR_PAUSE_NOTE_WAITING, "waiting server: line %u",
                  (unsigned)id);

    UT_ASSERT(lvSpecWaitChoose(false, false,
                               SIM_PAUSE_FLAG_GAME | SIM_PAUSE_FLAG_BOTS,
                               SIM_PAUSE_REASON_MANUAL, &id) ==
              LV_SPEC_WAIT_PAUSED);
    UT_ASSERT_MSG(id == STR_PAUSE_NOTE_GAME, "manual pause: line %u",
                  (unsigned)id);

    /* A bot pause alone does not stand in for "connecting". */
    UT_ASSERT(lvSpecWaitChoose(false, false, SIM_PAUSE_FLAG_BOTS,
                               SIM_PAUSE_REASON_MANUAL, &id) ==
              LV_SPEC_WAIT_CONNECTING);
    UT_ASSERT(id == STR_LV_SPEC_CONNECTING);

    UT_ASSERT(lvSpecWaitChoose(false, false, 0, SIM_PAUSE_REASON_NONE, &id) ==
              LV_SPEC_WAIT_CONNECTING);
    UT_ASSERT(id == STR_LV_SPEC_CONNECTING);

    /* A known countdown is shown, paused or not. */
    UT_ASSERT(lvSpecWaitChoose(false, true, SIM_PAUSE_FLAG_GAME,
                               SIM_PAUSE_REASON_NO_HUMANS, &id) ==
              LV_SPEC_WAIT_COUNTDOWN);
    UT_ASSERT(id == STR_LV_SPEC_BEGINS_IN_FMT);

    /* A lost connection comes first. */
    UT_ASSERT(lvSpecWaitChoose(true, true, SIM_PAUSE_FLAG_GAME,
                               SIM_PAUSE_REASON_NO_HUMANS, &id) ==
              LV_SPEC_WAIT_LOST);
    UT_ASSERT(id == STR_LV_SPEC_CONNECTION_LOST);
    return 0;
}
