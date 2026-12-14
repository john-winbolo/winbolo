/*
 * Coverage for the dedicated server's operator console (server_console.c).
 *
 * The command set used to be a static function next to main() in
 * servermain.c, which no test binary links. It now parses a line here and
 * reaches the server through ServerConsoleOps, so these tests can drive
 * every command with recording callbacks and no server at all.
 *
 * runLine() feeds a line exactly the way both input loops do: the
 * operator's line is kept verbatim in saveBuff and lower-cased in keyBuff,
 * and the command word is matched against the lower-cased copy.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
  #include <unistd.h>
#endif

#include <lua.h>
#include <lauxlib.h>

#include "server_console.h"
#include "server_memreport.h"
#include "bot_mem_report.h"
#include "test_harness.h"

typedef struct {
    int  lockCalls;
    bool lastLock;
    int  infoCalls;
    int  saveMapCalls;
    char lastPath[SERVER_CONSOLE_LINE];
    bool saveMapResult;
    int  sayCalls;
    char lastSay[SERVER_CONSOLE_LINE];
    int  logSayCalls;
    int  lastLogLen;
    char lastLog[256];
    int  statusCalls;
    int  kickCalls;
    char lastKick[64];
    int  hostCalls;
    char lastHost[64];
    bool hostResult;
    int  reloadCalls;
    bool reloadResult;
    int  memCalls;
    bool lastMemDeep;
    int  pauseCalls;
    int  lastPauseTarget;
    bool lastPaused;
    int  pauseStatusCalls;
    int  botCalls;
    int  lastBotPlayer;
    char lastBotWhat[32];
    char lastBotValue[64];
    int  netCalls;
    char lastNetLine[SERVER_CONSOLE_LINE];
    bool netResult;
} ConsoleRec;

static ConsoleRec g_rec;

static void recSetLock(bool locked) {
    g_rec.lockCalls++;
    g_rec.lastLock = locked;
}

static void recInfo(void) { g_rec.infoCalls++; }

static bool recSaveMap(const char *path) {
    g_rec.saveMapCalls++;
    snprintf(g_rec.lastPath, sizeof(g_rec.lastPath), "%s", path);
    return g_rec.saveMapResult;
}

static void recSay(const char *text) {
    g_rec.sayCalls++;
    snprintf(g_rec.lastSay, sizeof(g_rec.lastSay), "%s", text);
}

static void recLogSay(const char *pstr) {
    g_rec.logSayCalls++;
    g_rec.lastLogLen = (unsigned char)pstr[0];
    memcpy(g_rec.lastLog, pstr + 1, (size_t)g_rec.lastLogLen);
    g_rec.lastLog[g_rec.lastLogLen] = '\0';
}

static void recStatus(void) { g_rec.statusCalls++; }

static void recKick(const char *name) {
    g_rec.kickCalls++;
    snprintf(g_rec.lastKick, sizeof(g_rec.lastKick), "%s", name);
}

static bool recSetHost(const char *name) {
    g_rec.hostCalls++;
    snprintf(g_rec.lastHost, sizeof(g_rec.lastHost), "%s", name);
    return g_rec.hostResult;
}

static bool recReloadScenario(char *msg, size_t msgLen) {
    g_rec.reloadCalls++;
    snprintf(msg, msgLen, "%s",
             g_rec.reloadResult ? "reloaded" : "nothing to reload");
    return g_rec.reloadResult;
}

static void recMemReport(bool deep) {
    g_rec.memCalls++;
    g_rec.lastMemDeep = deep;
}

static void recSetPause(int target, bool paused, char *msg, size_t msgLen) {
    g_rec.pauseCalls++;
    g_rec.lastPauseTarget = target;
    g_rec.lastPaused = paused;
    snprintf(msg, msgLen, "pause %d %d", target, (int)paused);
}

static void recPauseStatus(char *msg, size_t msgLen) {
    g_rec.pauseStatusCalls++;
    snprintf(msg, msgLen, "status");
}

static bool recBotSet(int player, const char *what, const char *value,
                      char *msg, size_t msgLen) {
    g_rec.botCalls++;
    g_rec.lastBotPlayer = player;
    snprintf(g_rec.lastBotWhat, sizeof(g_rec.lastBotWhat), "%s", what);
    snprintf(g_rec.lastBotValue, sizeof(g_rec.lastBotValue), "%s", value);
    snprintf(msg, msgLen, "set");
    return true;
}

static bool recNetCmd(const char *line, char *msg, size_t msgLen) {
    g_rec.netCalls++;
    snprintf(g_rec.lastNetLine, sizeof(g_rec.lastNetLine), "%s", line);
    snprintf(msg, msgLen, "net");
    return g_rec.netResult;
}

/* Positional, like the server's own list, so a new entry goes last. */
static const ServerConsoleOps kRecOps = {
    recSetLock, recInfo, recSaveMap, recSay,
    recLogSay,  recStatus, recKick,  recSetHost,
    recReloadScenario, recMemReport,
    recSetPause, recPauseStatus,
    recBotSet,
    NULL,         /* debugCmd */
    recNetCmd
};

/* Fresh recorder; both "did it work" ops answer yes unless a test says
 * otherwise. */
static void recReset(void) {
    memset(&g_rec, 0, sizeof(g_rec));
    g_rec.saveMapResult = true;
    g_rec.hostResult = true;
    g_rec.reloadResult = true;
    g_rec.netResult = true;
}

/* Run one line through the dispatcher the way the input loops do. */
static void runLine(const char *line) {
    char keyBuff[SERVER_CONSOLE_LINE];
    char saveBuff[SERVER_CONSOLE_LINE];

    snprintf(saveBuff, sizeof(saveBuff), "%s", line);
    snprintf(keyBuff, sizeof(keyBuff), "%s", line);
    strlower(keyBuff);
    serverConsoleDispatch(&kRecOps, keyBuff, saveBuff);
}

int run_console_lock_unlock(void) {
    recReset();
    runLine("lock\n");
    UT_ASSERT_MSG(g_rec.lockCalls == 1 && g_rec.lastLock == true,
                  "lock should lock the server (calls=%d locked=%d)",
                  g_rec.lockCalls, (int)g_rec.lastLock);

    /* "unlock" must be tested before "lock" or it matches neither. */
    recReset();
    runLine("unlock\n");
    UT_ASSERT_MSG(g_rec.lockCalls == 1 && g_rec.lastLock == false,
                  "unlock should unlock the server (calls=%d locked=%d)",
                  g_rec.lockCalls, (int)g_rec.lastLock);

    /* The operator's capitalisation must not matter. */
    recReset();
    runLine("UnLock\n");
    UT_ASSERT_MSG(g_rec.lockCalls == 1 && g_rec.lastLock == false,
                  "UnLock should unlock the server (calls=%d locked=%d)",
                  g_rec.lockCalls, (int)g_rec.lastLock);
    return 0;
}

int run_console_info_and_status(void) {
    recReset();
    runLine("info\n");
    UT_ASSERT_MSG(g_rec.infoCalls == 1, "info should print game information");

    recReset();
    runLine("status\n");
    UT_ASSERT_MSG(g_rec.statusCalls == 1, "status should list the players");
    return 0;
}

int run_console_savemap_path(void) {
    recReset();
    runLine("savemap mymap\n");
    UT_ASSERT_MSG(g_rec.saveMapCalls == 1 && strcmp(g_rec.lastPath, "mymap.map") == 0,
                  ".map should be appended, got '%s'", g_rec.lastPath);

    recReset();
    runLine("savemap already.map\n");
    UT_ASSERT_MSG(g_rec.saveMapCalls == 1 && strcmp(g_rec.lastPath, "already.map") == 0,
                  ".map must not be doubled, got '%s'", g_rec.lastPath);

    /* Leading whitespace after the command word is skipped, and the path
     * comes from the original-case copy — a lower-cased path would not
     * open on a case-sensitive filesystem. */
    recReset();
    runLine("savemap \t Ashes_To_Ashes\n");
    UT_ASSERT_MSG(g_rec.saveMapCalls == 1 &&
                  strcmp(g_rec.lastPath, "Ashes_To_Ashes.map") == 0,
                  "savemap should keep the operator's case, got '%s'", g_rec.lastPath);

    /* No filename at all is refused rather than saved to "". */
    recReset();
    runLine("savemap\n");
    UT_ASSERT_MSG(g_rec.saveMapCalls == 0,
                  "savemap with no filename should not save (calls=%d)",
                  g_rec.saveMapCalls);

    recReset();
    runLine("savemap    \n");
    UT_ASSERT_MSG(g_rec.saveMapCalls == 0,
                  "savemap with only whitespace should not save (calls=%d)",
                  g_rec.saveMapCalls);
    return 0;
}

/* netimpair and netfix reach the netCmd op with the lower-cased line; a
 * longer word that starts the same does not. */
int run_console_net_commands(void) {
    recReset();
    runLine("NetImpair loss=15,lanonly=1\n");
    UT_ASSERT_MSG(g_rec.netCalls == 1 &&
                  strcmp(g_rec.lastNetLine, "netimpair loss=15,lanonly=1\n") == 0,
                  "netimpair should reach netCmd, got %d '%s'",
                  g_rec.netCalls, g_rec.lastNetLine);

    recReset();
    runLine("netimpair\n");
    runLine("netimpair");
    runLine("netfix\n");
    runLine("netfix off 767,768\n");
    UT_ASSERT_MSG(g_rec.netCalls == 4, "4 net lines gave %d calls",
                  g_rec.netCalls);
    UT_ASSERT(strcmp(g_rec.lastNetLine, "netfix off 767,768\n") == 0);

    /* A failed command is still one call and nothing else runs. */
    recReset();
    g_rec.netResult = false;
    runLine("netfix sideways\n");
    UT_ASSERT(g_rec.netCalls == 1 && g_rec.statusCalls == 0);

    recReset();
    runLine("netfixes\n");
    runLine("netimpairment\n");
    UT_ASSERT_MSG(g_rec.netCalls == 0, "longer words must not reach netCmd");
    return 0;
}

int run_console_unknown_command_is_inert(void) {
    recReset();
    runLine("wibble\n");
    UT_ASSERT_MSG(g_rec.lockCalls == 0 && g_rec.infoCalls == 0 &&
                  g_rec.saveMapCalls == 0 && g_rec.sayCalls == 0 &&
                  g_rec.statusCalls == 0 && g_rec.kickCalls == 0 &&
                  g_rec.hostCalls == 0,
                  "an unknown command must not reach the server");

    /* A bare newline (the operator just pressed return) and the empty line
     * the loop supplies on a select() timeout are both no-ops. */
    recReset();
    runLine("\n");
    runLine("");
    UT_ASSERT_MSG(g_rec.lockCalls == 0 && g_rec.infoCalls == 0 &&
                  g_rec.saveMapCalls == 0 && g_rec.sayCalls == 0 &&
                  g_rec.statusCalls == 0 && g_rec.kickCalls == 0 &&
                  g_rec.hostCalls == 0,
                  "an empty line must not reach the server");
    return 0;
}

int run_console_kick_and_host(void) {
    /* kick and host name-match case-insensitively (the help text says so),
     * so both deliberately read the lower-cased copy of the line. */
    recReset();
    runLine("kick Fred\n");
    UT_ASSERT_MSG(g_rec.kickCalls == 1 && strcmp(g_rec.lastKick, "fred") == 0,
                  "kick should pass the name through, got '%s'", g_rec.lastKick);

    recReset();
    runLine("host Fred\n");
    UT_ASSERT_MSG(g_rec.hostCalls == 1 && strcmp(g_rec.lastHost, "fred") == 0,
                  "host should pass the name through, got '%s'", g_rec.lastHost);

    /* No such player: the command reports it and changes nothing. */
    recReset();
    g_rec.hostResult = false;
    runLine("host Nobody\n");
    UT_ASSERT_MSG(g_rec.hostCalls == 1, "host should still be attempted");
    return 0;
}

/* say sends the message to every player and records it in the replay log.
 * Both copies must read the operator's own capitalisation: the command
 * word is matched against a lower-cased copy of the line, and the message
 * used to be taken from that copy, so "Say Round starts in 5" reached
 * every player as "round starts in 5". */
int run_console_say_keeps_case(void) {
    recReset();
    runLine("Say Round starts in 5\n");
    UT_ASSERT_MSG(g_rec.sayCalls == 1,
                  "say should broadcast once (calls=%d)", g_rec.sayCalls);
    /* The broadcast still carries the line's trailing newline — trimming
     * that is a separate change. */
    UT_ASSERT_MSG(strcmp(g_rec.lastSay, "Round starts in 5\n") == 0,
                  "the broadcast should keep the operator's case, got '%s'",
                  g_rec.lastSay);
    UT_ASSERT_MSG(g_rec.logSayCalls == 1 &&
                  strcmp(g_rec.lastLog, "Round starts in 5") == 0,
                  "the logged message should keep the operator's case, got '%s'",
                  g_rec.lastLog);
    UT_ASSERT_MSG(g_rec.lastLogLen == 17,
                  "the pascal length byte should count the trimmed message, got %d",
                  g_rec.lastLogLen);

    /* A line with no trailing newline logs the whole message. */
    recReset();
    runLine("say GG");
    UT_ASSERT_MSG(g_rec.sayCalls == 1 && strcmp(g_rec.lastSay, "GG") == 0,
                  "say without a newline should broadcast the message, got '%s'",
                  g_rec.lastSay);
    UT_ASSERT_MSG(g_rec.logSayCalls == 1 && g_rec.lastLogLen == 2 &&
                  strcmp(g_rec.lastLog, "GG") == 0,
                  "say without a newline should log the message, got '%s'",
                  g_rec.lastLog);

    /* "say" with no message is not the say command at all — the branch
     * matches "say " — so it reaches nothing. */
    recReset();
    runLine("say\n");
    UT_ASSERT_MSG(g_rec.sayCalls == 0 && g_rec.logSayCalls == 0,
                  "say with no message should send nothing");
    return 0;
}

/* A console line does not always end in a newline: a command piped in
 * without a final one, or stdin at EOF, delivers the line bare. kick and
 * host used to strip the last character unconditionally, which ate the
 * last character of the name — and wrote a NUL one byte in front of the
 * buffer when the name was empty as well (an out-of-bounds write these
 * cases trip under a sanitiser build). */
int run_console_kick_host_without_newline(void) {
    recReset();
    runLine("kick fred");
    UT_ASSERT_MSG(g_rec.kickCalls == 1 && strcmp(g_rec.lastKick, "fred") == 0,
                  "a name with no trailing newline must keep its last "
                  "character, got '%s'", g_rec.lastKick);

    recReset();
    runLine("host fred");
    UT_ASSERT_MSG(g_rec.hostCalls == 1 && strcmp(g_rec.lastHost, "fred") == 0,
                  "a name with no trailing newline must keep its last "
                  "character, got '%s'", g_rec.lastHost);

    /* Nothing after the command word, and no newline to strip. */
    recReset();
    runLine("kick ");
    UT_ASSERT_MSG(g_rec.kickCalls == 1 && g_rec.lastKick[0] == '\0',
                  "an empty kick name should stay empty, got '%s'",
                  g_rec.lastKick);

    recReset();
    runLine("host ");
    UT_ASSERT_MSG(g_rec.hostCalls == 1 && g_rec.lastHost[0] == '\0',
                  "an empty host name should stay empty, got '%s'",
                  g_rec.lastHost);

    /* A line that came through a CRLF pipe loses both bytes. */
    recReset();
    runLine("kick fred\r\n");
    UT_ASSERT_MSG(g_rec.kickCalls == 1 && strcmp(g_rec.lastKick, "fred") == 0,
                  "a CRLF line should not leave a stray return, got '%s'",
                  g_rec.lastKick);

    /* A name longer than the 32-character buffer is truncated, not
     * overrun. */
    recReset();
    runLine("kick 0123456789012345678901234567890123456789\n");
    UT_ASSERT_MSG(g_rec.kickCalls == 1 && strlen(g_rec.lastKick) == 32,
                  "an over-long name should be cut to 32 characters, got %d",
                  (int)strlen(g_rec.lastKick));
    return 0;
}

/* The console reader must tell its caller that stdin has ended.
 *
 * The Linux loop used to throw away the result of fgets. Once stdin hit
 * EOF — a server put in the background without -noinput, or a closed
 * pipe — select() reported the descriptor readable for ever, fgets failed
 * without touching the buffer, and the loop re-ran whatever command it
 * had read last on every pass with no delay: a core burnt, and every
 * player spammed if that command happened to be a say.
 *
 * Windows reads its console on a background thread instead, so the reader
 * (and this test) are POSIX-only. */
int run_console_read_reports_eof(void) {
#ifndef _WIN32
    char path[] = "ut_console_readXXXXXX";
    char buf[SERVER_CONSOLE_LINE];
    ServerConsoleRead r;
    FILE *f;
    int fd;
    int i;

    fd = mkstemp(path);
    UT_ASSERT_MSG(fd >= 0, "could not create a temp file for the reader test");
    f = fdopen(fd, "w+");
    UT_ASSERT_MSG(f != NULL, "could not open the temp file");
    fputs("lock\nSay Hello\n", f);
    fflush(f);
    rewind(f);

    r = serverConsoleReadLine(f, buf, sizeof(buf), 1);
    UT_ASSERT_MSG(r == SERVER_CONSOLE_READ_LINE && strcmp(buf, "lock\n") == 0,
                  "first line should read back, got %d '%s'", (int)r, buf);

    r = serverConsoleReadLine(f, buf, sizeof(buf), 1);
    UT_ASSERT_MSG(r == SERVER_CONSOLE_READ_LINE && strcmp(buf, "Say Hello\n") == 0,
                  "second line should read back, got %d '%s'", (int)r, buf);

    /* End of the stream, and it stays that way — with the buffer cleared,
     * so a caller that dispatches what is in it runs nothing. */
    for (i = 0; i < 3; i++) {
        r = serverConsoleReadLine(f, buf, sizeof(buf), 1);
        UT_ASSERT_MSG(r == SERVER_CONSOLE_READ_EOF,
                      "read %d past the end should report EOF, got %d", i, (int)r);
        UT_ASSERT_MSG(buf[0] == '\0',
                      "the buffer should be empty at EOF, got '%s'", buf);
    }

    fclose(f);
    remove(path);
#endif
    return 0;
}

/* mem asks for the plain report and memdeep for the deep one; neither is
 * mistaken for the other, and a server without the op answers instead of
 * crashing. */
int run_console_mem_report(void) {
    recReset();
    runLine("mem\n");
    UT_ASSERT_MSG(g_rec.memCalls == 1 && !g_rec.lastMemDeep,
                  "mem should ask for a plain report (calls=%d deep=%d)",
                  g_rec.memCalls, (int)g_rec.lastMemDeep);

    recReset();
    runLine("MemDeep\n");
    UT_ASSERT_MSG(g_rec.memCalls == 1 && g_rec.lastMemDeep,
                  "memdeep should ask for a deep report (calls=%d deep=%d)",
                  g_rec.memCalls, (int)g_rec.lastMemDeep);

    {
        ServerConsoleOps noMem = kRecOps;
        char keyBuff[SERVER_CONSOLE_LINE] = "mem\n";
        char saveBuff[SERVER_CONSOLE_LINE] = "mem\n";
        recReset();
        noMem.memReport = NULL;
        serverConsoleDispatch(&noMem, keyBuff, saveBuff);
        UT_ASSERT_MSG(g_rec.memCalls == 0,
                  "a NULL memReport must not be called (calls=%d)",
                  g_rec.memCalls);
    }
    return 0;
}

/* bot <n> <setting> <value> reaches botSet with the three words; a line
 * missing a word, and a server with no botSet, call nothing. */
int run_console_bot_set(void) {
    recReset();
    runLine("Bot 3 Difficulty Easy\n");
    UT_ASSERT_MSG(g_rec.botCalls == 1 && g_rec.lastBotPlayer == 3 &&
                  strcmp(g_rec.lastBotWhat, "difficulty") == 0 &&
                  strcmp(g_rec.lastBotValue, "easy") == 0,
                  "bot 3 difficulty easy gave calls=%d player=%d '%s' '%s'",
                  g_rec.botCalls, g_rec.lastBotPlayer, g_rec.lastBotWhat,
                  g_rec.lastBotValue);

    recReset();
    runLine("bot 0 brain 2\n");
    UT_ASSERT_MSG(g_rec.botCalls == 1 && g_rec.lastBotPlayer == 0 &&
                  strcmp(g_rec.lastBotWhat, "brain") == 0 &&
                  strcmp(g_rec.lastBotValue, "2") == 0,
                  "bot 0 brain 2 gave calls=%d player=%d '%s' '%s'",
                  g_rec.botCalls, g_rec.lastBotPlayer, g_rec.lastBotWhat,
                  g_rec.lastBotValue);

    recReset();
    runLine("bot 1 brain\n");
    UT_ASSERT_MSG(g_rec.botCalls == 0,
                  "a line with no value must not call botSet (calls=%d)",
                  g_rec.botCalls);

    {
        ServerConsoleOps noBot = kRecOps;
        char keyBuff[SERVER_CONSOLE_LINE] = "bot 1 brain 0\n";
        char saveBuff[SERVER_CONSOLE_LINE] = "bot 1 brain 0\n";
        recReset();
        noBot.botSet = NULL;
        serverConsoleDispatch(&noBot, keyBuff, saveBuff);
        UT_ASSERT_MSG(g_rec.botCalls == 0,
                      "a NULL botSet must not be called (calls=%d)",
                      g_rec.botCalls);
    }
    return 0;
}

/* The timed memory report is off unless a flag turns it on. A bare
 * -memreport means the default period, a number sets it, 0 keeps it off,
 * and -memreportdeep alone turns it on at the default period. */
int run_memreport_flags(void) {
    char warn[256];
    double m;
    const double def = (double)SERVER_MEMREPORT_DEFAULT_MINUTES;

    m = serverMemReportPeriodFromArgs(false, NULL, false, warn, sizeof(warn));
    UT_ASSERT_MSG(m == 0.0 && warn[0] == '\0',
                  "no flag should leave the report off (got %g '%s')", m, warn);

    m = serverMemReportPeriodFromArgs(true, NULL, false, warn, sizeof(warn));
    UT_ASSERT_MSG(m == def && warn[0] == '\0',
                  "a bare last -memreport should use the default (got %g)", m);

    m = serverMemReportPeriodFromArgs(true, "-quiet", false, warn, sizeof(warn));
    UT_ASSERT_MSG(m == def && warn[0] == '\0',
                  "-memreport before another flag should use the default "
                  "(got %g '%s')", m, warn);

    m = serverMemReportPeriodFromArgs(true, "2.5", false, warn, sizeof(warn));
    UT_ASSERT_MSG(m == 2.5 && warn[0] == '\0',
                  "-memreport 2.5 should give 2.5 minutes (got %g)", m);

    m = serverMemReportPeriodFromArgs(true, "0", false, warn, sizeof(warn));
    UT_ASSERT_MSG(m == 0.0 && warn[0] == '\0',
                  "-memreport 0 should keep the report off (got %g)", m);

    m = serverMemReportPeriodFromArgs(true, "abc", false, warn, sizeof(warn));
    UT_ASSERT_MSG(m == def && strstr(warn, "not a number") != NULL,
                  "-memreport abc should warn and use the default "
                  "(got %g '%s')", m, warn);

    /* Numbers that are not usable periods warn and use the default; a
     * following flag ("-quiet" above) is still a bare -memreport. */
    {
        static const char *const bad[] = { "nan", "inf", "1e999", "-5" };
        for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            m = serverMemReportPeriodFromArgs(true, bad[i], false,
                                              warn, sizeof(warn));
            UT_ASSERT_MSG(m == def && strstr(warn, "not a usable number") != NULL,
                          "-memreport %s should warn and use the default "
                          "(got %g '%s')", bad[i], m, warn);
        }
    }

    m = serverMemReportPeriodFromArgs(false, NULL, true, warn, sizeof(warn));
    UT_ASSERT_MSG(m == def && warn[0] == '\0',
                  "-memreportdeep alone should turn the report on at the "
                  "default (got %g)", m);

    m = serverMemReportPeriodFromArgs(true, "3", true, warn, sizeof(warn));
    UT_ASSERT_MSG(m == 3.0 && warn[0] == '\0',
                  "-memreport 3 -memreportdeep should give 3 minutes "
                  "(got %g)", m);

    m = serverMemReportPeriodFromArgs(true, "0", true, warn, sizeof(warn));
    UT_ASSERT_MSG(m == 0.0 && strstr(warn, "no effect") != NULL,
                  "-memreport 0 -memreportdeep should stay off and warn "
                  "(got %g '%s')", m, warn);
    return 0;
}

/* A process figure that could not be read prints as "n/a", not as a
 * zero that looks real; a figure that was read prints in MB. */
int run_memreport_process_na(void) {
    ServerMemProcess pm;
    char buf[256];

    memset(&pm, 0, sizeof(pm));
    serverMemFormatProcess(&pm, buf, sizeof(buf));
    UT_ASSERT_MSG(strcmp(buf, "process rss n/a (peak n/a), private n/a, "
                              "virtual n/a") == 0,
                  "nothing read should print n/a for every figure, got '%s'",
                  buf);

    pm.rss = 3u * 1024u * 1024u;
    pm.haveRss = true;
    pm.virt = 0;
    pm.haveVirt = true;
    serverMemFormatProcess(&pm, buf, sizeof(buf));
    UT_ASSERT_MSG(strcmp(buf, "process rss 3.0 MB (peak n/a), private n/a, "
                              "virtual 0.0 MB") == 0,
                  "read figures should print in MB and the rest n/a, got '%s'",
                  buf);
    return 0;
}

/* Collects the deep walk's lines: the first (the summary) and whether
 * any line names the big table. */
typedef struct {
    int  lines;
    char summary[512];
    bool sawBig;
} MemDeepRec;

static void memDeepRecEmit(void *ctx, const char *line) {
    MemDeepRec *r = (MemDeepRec *)ctx;
    if (r->lines == 0) {
        snprintf(r->summary, sizeof(r->summary), "%s", line);
    } else if (strstr(line, "200 entries") != NULL &&
               strstr(line, ".big") != NULL) {
        r->sawBig = true;
    }
    r->lines++;
}

/* The deep walk finds the biggest table, leaves the Lua stack as it was,
 * and, when it reaches its object cap or its path budget, says on the
 * summary line that it stopped early rather than printing short counts
 * as if whole. Once stopped it queues nothing more, even as paths free
 * up: each big[i] holds a table t that a walk which kept going would
 * queue as big[i] is expanded. */
int run_memreport_deep_walk_cap(void) {
    lua_State *L = luaL_newstate();
    MemDeepRec r;
    int top;

    UT_ASSERT_MSG(L != NULL, "could not create a Lua state");
    lua_newtable(L);
    for (int i = 1; i <= 200; i++) {
        lua_newtable(L);
        lua_pushinteger(L, i);
        lua_setfield(L, -2, "n");
        lua_newtable(L);
        lua_setfield(L, -2, "t");
        lua_rawseti(L, -2, i);
    }
    lua_setglobal(L, "big");
    top = lua_gettop(L);

    memset(&r, 0, sizeof(r));
    botMemLuaDeepWalkState(L, 3, 5, 0, 0, memDeepRecEmit, &r);
    UT_ASSERT_MSG(lua_gettop(L) == top, "the walk should leave the stack "
                  "as it was (%d, was %d)", lua_gettop(L), top);
    UT_ASSERT_MSG(strncmp(r.summary, "[memdeep] bot p3: heap", 22) == 0,
                  "the summary line should come first, got '%s'", r.summary);
    UT_ASSERT_MSG(strstr(r.summary, "stopped early") == NULL &&
                  strstr(r.summary, "incomplete") == NULL,
                  "a small heap should be walked whole, got '%s'", r.summary);
    UT_ASSERT_MSG(r.sawBig, "the 200-entry table should be listed");

    memset(&r, 0, sizeof(r));
    botMemLuaDeepWalkState(L, 3, 5, 50, 0, memDeepRecEmit, &r);
    UT_ASSERT_MSG(lua_gettop(L) == top, "a capped walk should leave the "
                  "stack as it was (%d, was %d)", lua_gettop(L), top);
    UT_ASSERT_MSG(strstr(r.summary, "stopped early at 50 objects") != NULL,
                  "a walk that hits its cap should say so, got '%s'",
                  r.summary);

    /* A 256-byte budget holds at most 25 paths of 10 bytes or more
     * ("_G.big[1]" and longer) plus the three roots. */
    memset(&r, 0, sizeof(r));
    botMemLuaDeepWalkState(L, 3, 5, 0, 256, memDeepRecEmit, &r);
    UT_ASSERT_MSG(lua_gettop(L) == top, "a budget-stopped walk should leave "
                  "the stack as it was (%d, was %d)", lua_gettop(L), top);
    {
        const char *at = strstr(r.summary, "stopped early at ");
        int n = -1;
        UT_ASSERT_MSG(at != NULL, "a walk that hits its path budget should "
                      "say so, got '%s'", r.summary);
        n = atoi(at + strlen("stopped early at "));
        UT_ASSERT_MSG(n > 3 && n <= 28, "a walk stopped by its budget should "
                      "queue nothing more (stopped at %d objects)", n);
    }

    lua_close(L);
    return 0;
}

/* A console with nothing typed on it times out and leaves an empty
 * buffer, and a pipe whose writer goes away reports EOF rather than
 * handing back the last line again. */
int run_console_read_timeout_then_eof(void) {
#ifndef _WIN32
    int fds[2];
    char buf[SERVER_CONSOLE_LINE];
    ServerConsoleRead r;
    FILE *f;

    UT_ASSERT_MSG(pipe(fds) == 0, "could not create a pipe");
    f = fdopen(fds[0], "r");
    UT_ASSERT_MSG(f != NULL, "could not open the pipe read end");

    /* Nothing written yet. */
    r = serverConsoleReadLine(f, buf, sizeof(buf), 1);
    UT_ASSERT_MSG(r == SERVER_CONSOLE_READ_TIMEOUT,
                  "an idle console should time out, got %d", (int)r);
    UT_ASSERT_MSG(buf[0] == '\0',
                  "a timeout should leave the buffer empty, got '%s'", buf);

    UT_ASSERT_MSG(write(fds[1], "status\n", 7) == 7, "could not write to the pipe");
    r = serverConsoleReadLine(f, buf, sizeof(buf), 1);
    UT_ASSERT_MSG(r == SERVER_CONSOLE_READ_LINE && strcmp(buf, "status\n") == 0,
                  "a written line should read back, got %d '%s'", (int)r, buf);

    /* The writer goes away: the read end is readable at once and stays
     * that way, which is exactly the case the loop used to spin on. */
    close(fds[1]);
    r = serverConsoleReadLine(f, buf, sizeof(buf), 1);
    UT_ASSERT_MSG(r == SERVER_CONSOLE_READ_EOF,
                  "a closed pipe should report EOF, got %d", (int)r);
    UT_ASSERT_MSG(buf[0] == '\0',
                  "EOF should leave the buffer empty, got '%s'", buf);

    fclose(f);
#endif
    return 0;
}

/* pausebots / resumebots / pausegame / resumegame each reach setPause with
 * the right target (0 = bots, 1 = game) and on/off; pausestatus and its
 * other name botstatus reach pauseStatus. Case does not matter, and a NULL
 * op is not called. */
int run_console_pause_commands(void) {
    static const struct {
        const char *line;
        int         target;
        bool        paused;
    } kCases[] = {
        { "pausebots\n",  0, true  },
        { "resumebots\n", 0, false },
        { "pausegame\n",  1, true  },
        { "resumegame\n", 1, false },
        { "PauseGame\n",  1, true  },
        { "ResumeBots",   0, false },
    };
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        recReset();
        runLine(kCases[i].line);
        UT_ASSERT_MSG(g_rec.pauseCalls == 1 &&
                      g_rec.lastPauseTarget == kCases[i].target &&
                      g_rec.lastPaused == kCases[i].paused,
                      "'%s' gave calls=%d target=%d paused=%d",
                      kCases[i].line, g_rec.pauseCalls,
                      g_rec.lastPauseTarget, (int)g_rec.lastPaused);
        UT_ASSERT_MSG(g_rec.statusCalls == 0 && g_rec.pauseStatusCalls == 0,
                      "'%s' must not run a status command", kCases[i].line);
    }

    recReset();
    runLine("pausestatus\n");
    UT_ASSERT_MSG(g_rec.pauseStatusCalls == 1 && g_rec.pauseCalls == 0,
                  "pausestatus should print the pause status (calls=%d)",
                  g_rec.pauseStatusCalls);
    recReset();
    runLine("BotStatus\n");
    UT_ASSERT_MSG(g_rec.pauseStatusCalls == 1 && g_rec.statusCalls == 0,
                  "botstatus should print the pause status, not the player "
                  "list (calls=%d status=%d)",
                  g_rec.pauseStatusCalls, g_rec.statusCalls);

    {
        ServerConsoleOps noPause = kRecOps;
        char keyBuff[SERVER_CONSOLE_LINE] = "pausebots\n";
        char saveBuff[SERVER_CONSOLE_LINE] = "pausebots\n";
        recReset();
        noPause.setPause = NULL;
        noPause.pauseStatus = NULL;
        serverConsoleDispatch(&noPause, keyBuff, saveBuff);
        snprintf(keyBuff, sizeof(keyBuff), "pausestatus\n");
        snprintf(saveBuff, sizeof(saveBuff), "pausestatus\n");
        serverConsoleDispatch(&noPause, keyBuff, saveBuff);
        UT_ASSERT_MSG(g_rec.pauseCalls == 0 && g_rec.pauseStatusCalls == 0,
                      "NULL pause ops must not be called");
    }
    return 0;
}
