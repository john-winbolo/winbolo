/*
 * The commands of WinBoloBotHost --interactive: line splitting and command
 * matching (bothost_console.h).
 */
#include "bothost_console.h"

#include <stdio.h>
#include <string.h>

void botHostConsoleSplitInit(BotHostConsoleSplit *s) {
    memset(s, 0, sizeof(*s));
}

/* Give the kept line to fn and start a new one. */
static void splitEmit(BotHostConsoleSplit *s, BotHostConsoleLineFn fn,
                      void *ctx) {
    s->buf[s->len] = '\0';
    if (fn != NULL) fn(ctx, s->overlong ? "" : s->buf, s->overlong);
    s->len = 0;
    s->overlong = false;
}

void botHostConsoleSplitFeed(BotHostConsoleSplit *s, const char *data,
                             size_t n, BotHostConsoleLineFn fn, void *ctx) {
    size_t i;
    for (i = 0; i < n; i++) {
        char c = data[i];
        if (c == '\n') {
            splitEmit(s, fn, ctx);
            continue;
        }
        if (s->overlong) continue;
        if (s->len >= BOT_HOST_CONSOLE_LINE_MAX) {
            s->overlong = true;
            s->len = 0;
            continue;
        }
        s->buf[s->len++] = c;
    }
}

void botHostConsoleSplitEnd(BotHostConsoleSplit *s, BotHostConsoleLineFn fn,
                            void *ctx) {
    if (s->len > 0 || s->overlong) splitEmit(s, fn, ctx);
}

static bool isTrimmed(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f';
}

/* a and b the same, case not counted (ASCII letters only). */
static bool sameWord(const char *a, size_t len, const char *b) {
    size_t i;
    if (strlen(b) != len) return false;
    for (i = 0; i < len; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

BotHostConsoleCmd botHostConsoleParse(const char *line, char *word,
                                      size_t cap) {
    size_t start = 0, end;
    if (word != NULL && cap > 0) word[0] = '\0';
    if (line == NULL) return BOT_HOST_CMD_NONE;
    end = strlen(line);
    while (start < end && isTrimmed(line[start])) start++;
    while (end > start && isTrimmed(line[end - 1])) end--;
    if (word != NULL && cap > 0) {
        size_t n = end - start;
        if (n > cap - 1) n = cap - 1;
        memcpy(word, line + start, n);
        word[n] = '\0';
    }
    if (end == start) return BOT_HOST_CMD_NONE;
    if (sameWord(line + start, end - start, "quit")) return BOT_HOST_CMD_QUIT;
    if (sameWord(line + start, end - start, "info")) return BOT_HOST_CMD_INFO;
    if (sameWord(line + start, end - start, "help")) return BOT_HOST_CMD_HELP;
    return BOT_HOST_CMD_UNKNOWN;
}

const char *botHostConsoleHelpText(void) {
    return "Commands:\n"
           "  info  the Bot Host's slots, servers, CPU and bot pool\n"
           "  help  this list\n"
           "  quit  stop the Bot Host; each server is told it is leaving\n";
}

void botHostConsoleUnknownText(const char *word, char *out, size_t cap) {
    if (out == NULL || cap == 0) return;
    snprintf(out, cap, "\"%s\" is not a command; type help for the list\n",
             word != NULL ? word : "");
}

#define CONSOLE_TEXT(x) #x
#define CONSOLE_NUMBER(x) CONSOLE_TEXT(x)

const char *botHostConsoleOverlongText(void) {
    return "That line is over " CONSOLE_NUMBER(BOT_HOST_CONSOLE_LINE_MAX)
           " characters and is not a command; type help for the list\n";
}
