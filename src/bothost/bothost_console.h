/*
 * The commands of WinBoloBotHost --interactive: the parts that hold no
 * host state. The host's reader thread reads stdin in blocks and gives
 * them to a BotHostConsoleSplit, which cuts them into lines. The host's
 * main loop then matches each line to a command (botHostConsoleParse) and
 * runs it.
 *
 * Plain C with no other part of the program, so the unit tests can drive
 * it.
 */
#ifndef BOTHOST_CONSOLE_H
#define BOTHOST_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The longest line read as a command, without its newline. A longer line
 * is thrown away up to its newline and gets one answer
 * (botHostConsoleOverlongText). A plain number: the answer's text is made
 * from it. */
#define BOT_HOST_CONSOLE_LINE_MAX 256

typedef enum {
    BOT_HOST_CMD_NONE,      /* an empty line: nothing is done */
    BOT_HOST_CMD_QUIT,
    BOT_HOST_CMD_INFO,
    BOT_HOST_CMD_HELP,
    BOT_HOST_CMD_UNKNOWN
} BotHostConsoleCmd;

/* A line called back by the splitter. overlong: the line was longer than
 * BOT_HOST_CONSOLE_LINE_MAX; line is then "". */
typedef void (*BotHostConsoleLineFn)(void *ctx, const char *line,
                                     bool overlong);

/* The part of a line read so far. */
typedef struct {
    char   buf[BOT_HOST_CONSOLE_LINE_MAX + 1];
    size_t len;
    bool   overlong;   /* past the limit: the rest is thrown away */
} BotHostConsoleSplit;

void botHostConsoleSplitInit(BotHostConsoleSplit *s);

/* n bytes read from stdin. Each '\n' ends a line, and fn is called once
 * for it; a part with no '\n' yet is kept for the next call. A '\0' byte
 * counts as a byte of the line. */
void botHostConsoleSplitFeed(BotHostConsoleSplit *s, const char *data,
                             size_t n, BotHostConsoleLineFn fn, void *ctx);

/* The end of the input: a last line with no '\n' is called back as a
 * line. Nothing is called when nothing is kept. */
void botHostConsoleSplitEnd(BotHostConsoleSplit *s, BotHostConsoleLineFn fn,
                            void *ctx);

/* The command of line. Spaces, tabs and a CR at either end are removed,
 * and case does not count. word (cap bytes) gets the trimmed line, for the
 * answer to an unknown command; it may be NULL. */
BotHostConsoleCmd botHostConsoleParse(const char *line, char *word,
                                      size_t cap);

/* The answer to help: several lines, each ending in '\n'. */
const char *botHostConsoleHelpText(void);

/* The one-line answer to a line that is not a command, ending in '\n'. */
void botHostConsoleUnknownText(const char *word, char *out, size_t cap);

/* The one-line answer to a line over BOT_HOST_CONSOLE_LINE_MAX, ending in
 * '\n'. */
const char *botHostConsoleOverlongText(void);

#ifdef __cplusplus
}
#endif

#endif /* BOTHOST_CONSOLE_H */
