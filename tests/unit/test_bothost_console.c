/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The commands of WinBoloBotHost --interactive (bothost_console.h).
 *   1. bothost_console_split_lines: lines cut from blocks as read() gives
 *      them: a line across several blocks, several lines in one block,
 *      CRLF, an empty line, and a last line with no newline at the end of
 *      the input.
 *   2. bothost_console_overlong_line: a line over the limit is called back
 *      once as overlong, the rest of it up to its newline is thrown away,
 *      and the next line is read as normal; a line of exactly the limit is
 *      kept whole.
 *   3. bothost_console_parse: the commands with case and spaces at either
 *      end not counted, a trailing CR removed, an empty line is nothing,
 *      and any other text is an unknown command named in its answer.
 */
#include <stdio.h>
#include <string.h>

#include "bothost_console.h"
#include "test_harness.h"

#define TBC_MAX_LINES 16

typedef struct {
    int  count;
    char lines[TBC_MAX_LINES][BOT_HOST_CONSOLE_LINE_MAX + 1];
    bool overlong[TBC_MAX_LINES];
} TbcLines;

static void tbcOnLine(void *ctx, const char *line, bool overlong) {
    TbcLines *t = (TbcLines *)ctx;
    if (t->count >= TBC_MAX_LINES) return;
    snprintf(t->lines[t->count], sizeof(t->lines[0]), "%s", line);
    t->overlong[t->count] = overlong;
    t->count++;
}

static void tbcFeed(BotHostConsoleSplit *s, TbcLines *t, const char *text) {
    botHostConsoleSplitFeed(s, text, strlen(text), tbcOnLine, t);
}

int run_bothost_console_split_lines(void) {
    BotHostConsoleSplit s;
    TbcLines t;

    memset(&t, 0, sizeof(t));
    botHostConsoleSplitInit(&s);
    /* One line in three blocks: nothing until its newline. */
    tbcFeed(&s, &t, "in");
    UT_ASSERT(t.count == 0);
    tbcFeed(&s, &t, "f");
    UT_ASSERT(t.count == 0);
    tbcFeed(&s, &t, "o\nhe");
    UT_ASSERT_MSG(t.count == 1, "count %d", t.count);
    UT_ASSERT(strcmp(t.lines[0], "info") == 0 && !t.overlong[0]);
    /* The rest of the second line, a CRLF line, an empty line and a third
     * in one block. The CR stays in the line: the parse removes it. */
    tbcFeed(&s, &t, "lp\nquit\r\n\nnext\n");
    UT_ASSERT_MSG(t.count == 5, "count %d", t.count);
    UT_ASSERT(strcmp(t.lines[1], "help") == 0);
    UT_ASSERT(strcmp(t.lines[2], "quit\r") == 0);
    UT_ASSERT(strcmp(t.lines[3], "") == 0 && !t.overlong[3]);
    UT_ASSERT(strcmp(t.lines[4], "next") == 0);
    /* The end of the input with nothing kept calls nothing. */
    botHostConsoleSplitEnd(&s, tbcOnLine, &t);
    UT_ASSERT(t.count == 5);
    /* A last line with no newline is called back at the end. */
    tbcFeed(&s, &t, "qu");
    tbcFeed(&s, &t, "it");
    UT_ASSERT(t.count == 5);
    botHostConsoleSplitEnd(&s, tbcOnLine, &t);
    UT_ASSERT_MSG(t.count == 6, "count %d", t.count);
    UT_ASSERT(strcmp(t.lines[5], "quit") == 0);
    /* An empty block changes nothing. */
    botHostConsoleSplitFeed(&s, "", 0, tbcOnLine, &t);
    botHostConsoleSplitEnd(&s, tbcOnLine, &t);
    UT_ASSERT(t.count == 6);
    return 0;
}

int run_bothost_console_overlong_line(void) {
    BotHostConsoleSplit s;
    TbcLines t;
    char big[BOT_HOST_CONSOLE_LINE_MAX + 2];

    memset(&t, 0, sizeof(t));
    botHostConsoleSplitInit(&s);
    /* Exactly the limit: kept whole. */
    memset(big, 'a', BOT_HOST_CONSOLE_LINE_MAX);
    big[BOT_HOST_CONSOLE_LINE_MAX] = '\0';
    tbcFeed(&s, &t, big);
    tbcFeed(&s, &t, "\n");
    UT_ASSERT_MSG(t.count == 1, "count %d", t.count);
    UT_ASSERT(!t.overlong[0]);
    UT_ASSERT(strlen(t.lines[0]) == BOT_HOST_CONSOLE_LINE_MAX);

    /* One past the limit, in two blocks, with more text after it: one
     * overlong call at its newline, and nothing of it is read as a line. */
    big[BOT_HOST_CONSOLE_LINE_MAX] = 'b';
    big[BOT_HOST_CONSOLE_LINE_MAX + 1] = '\0';
    tbcFeed(&s, &t, big);
    UT_ASSERT(t.count == 1);
    tbcFeed(&s, &t, "quit quit quit");
    UT_ASSERT(t.count == 1);
    tbcFeed(&s, &t, "\r\nquit\n");
    UT_ASSERT_MSG(t.count == 3, "count %d", t.count);
    UT_ASSERT(t.overlong[1] && t.lines[1][0] == '\0');
    UT_ASSERT(!t.overlong[2] && strcmp(t.lines[2], "quit") == 0);

    /* An overlong line cut off by the end of the input: one overlong call. */
    tbcFeed(&s, &t, big);
    botHostConsoleSplitEnd(&s, tbcOnLine, &t);
    UT_ASSERT_MSG(t.count == 4, "count %d", t.count);
    UT_ASSERT(t.overlong[3]);
    UT_ASSERT(strstr(botHostConsoleOverlongText(), "256") != NULL);
    return 0;
}

int run_bothost_console_parse(void) {
    char word[BOT_HOST_CONSOLE_LINE_MAX + 1];
    char out[BOT_HOST_CONSOLE_LINE_MAX + 80];
    const char *help;

    UT_ASSERT(botHostConsoleParse("quit", word, sizeof(word)) ==
              BOT_HOST_CMD_QUIT);
    UT_ASSERT(botHostConsoleParse("QUIT", NULL, 0) == BOT_HOST_CMD_QUIT);
    UT_ASSERT(botHostConsoleParse("  Quit\r", word, sizeof(word)) ==
              BOT_HOST_CMD_QUIT);
    UT_ASSERT(strcmp(word, "Quit") == 0);
    UT_ASSERT(botHostConsoleParse("\tinfo \t", word, sizeof(word)) ==
              BOT_HOST_CMD_INFO);
    UT_ASSERT(botHostConsoleParse("Info", NULL, 0) == BOT_HOST_CMD_INFO);
    UT_ASSERT(botHostConsoleParse("hElP\r", NULL, 0) == BOT_HOST_CMD_HELP);

    /* Empty, or only spaces and a CR: nothing. */
    UT_ASSERT(botHostConsoleParse("", word, sizeof(word)) == BOT_HOST_CMD_NONE);
    UT_ASSERT(word[0] == '\0');
    UT_ASSERT(botHostConsoleParse("  \t\r", NULL, 0) == BOT_HOST_CMD_NONE);
    UT_ASSERT(botHostConsoleParse(NULL, NULL, 0) == BOT_HOST_CMD_NONE);

    /* Not a command: a longer or shorter word, two words, another word. */
    UT_ASSERT(botHostConsoleParse("quitx", NULL, 0) == BOT_HOST_CMD_UNKNOWN);
    UT_ASSERT(botHostConsoleParse("qui", NULL, 0) == BOT_HOST_CMD_UNKNOWN);
    UT_ASSERT(botHostConsoleParse("info now", NULL, 0) ==
              BOT_HOST_CMD_UNKNOWN);
    UT_ASSERT(botHostConsoleParse(" Lock \r", word, sizeof(word)) ==
              BOT_HOST_CMD_UNKNOWN);
    UT_ASSERT(strcmp(word, "Lock") == 0);
    botHostConsoleUnknownText(word, out, sizeof(out));
    UT_ASSERT_MSG(strcmp(out, "\"Lock\" is not a command; type help for "
                              "the list\n") == 0, "answer %s", out);
    /* One line: one newline, at the end. */
    UT_ASSERT(strchr(out, '\n') == out + strlen(out) - 1);

    /* A small word buffer cuts the word, never past its end. */
    UT_ASSERT(botHostConsoleParse("abcdef", word, 4) == BOT_HOST_CMD_UNKNOWN);
    UT_ASSERT(strcmp(word, "abc") == 0);

    help = botHostConsoleHelpText();
    UT_ASSERT(strstr(help, "info") != NULL);
    UT_ASSERT(strstr(help, "help") != NULL);
    UT_ASSERT(strstr(help, "quit") != NULL);
    return 0;
}
