/*
 * wb_log_console: one operator line on stderr and in the log file.
 *
 * What these cases pin:
 *   - with wb_log_init never called, the line reaches stderr, exactly the
 *     text given plus one newline, and nothing crashes;
 *   - with a log file open and the category enabled, the line is in the file
 *     with the category and priority text, and on stderr once (not a second
 *     time through SDL's default output);
 *   - a category WINBOLO_LOG leaves silent writes no file line, but the line
 *     is still on stderr;
 *   - with the console switched off, an INFO line is not on stderr but an
 *     ERROR line is, and the file still gets both;
 *   - a message longer than the function's stack buffer arrives whole.
 *
 * stderr is captured by pointing file descriptor 2 at a scratch file with
 * dup/dup2 and putting it back afterwards. Nothing is asserted while it is
 * pointed away, so a failure message always reaches the real stderr.
 *
 * wb_log_init reads WINBOLO_LOG and picks its own directory, so the cases
 * set the variable and call wb_log_test_set_dir to put the log file in this
 * test's scratch directory. Each case shuts logging down, clears the
 * variable and puts every category back at WARN, which is where test_main.c
 * left them.
 */

#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#ifdef _WIN32
#  include <io.h>
#  define wlc_dup  _dup
#  define wlc_dup2 _dup2
#  define wlc_close _close
#  define wlc_fileno _fileno
#else
#  include <unistd.h>
#  define wlc_dup  dup
#  define wlc_dup2 dup2
#  define wlc_close close
#  define wlc_fileno fileno
#endif

#include "test_harness.h"
#include "../../src/common/wb_log.h"

/* ---------------------------------------------------------------- */
/* stderr capture                                                    */
/* ---------------------------------------------------------------- */

static int s_savedStderr = -1;

static bool wlcCaptureBegin(const char *path) {
    FILE *f;
    fflush(stderr);
    f = fopen(path, "wb");
    if (!f) return false;
    s_savedStderr = wlc_dup(wlc_fileno(stderr));
    if (s_savedStderr < 0) {
        fclose(f);
        return false;
    }
    if (wlc_dup2(wlc_fileno(f), wlc_fileno(stderr)) < 0) {
        fclose(f);
        wlc_close(s_savedStderr);
        s_savedStderr = -1;
        return false;
    }
    fclose(f);
    return true;
}

static void wlcCaptureEnd(void) {
    fflush(stderr);
    if (s_savedStderr >= 0) {
        wlc_dup2(s_savedStderr, wlc_fileno(stderr));
        wlc_close(s_savedStderr);
        s_savedStderr = -1;
    }
}

/* The whole file as a NUL-terminated string; SDL_free it. An empty string
   for a file that cannot be read, so the checks below fail on content
   rather than crash. */
static char *wlcReadAll(const char *path) {
    size_t n = 0;
    char *data = (char *)SDL_LoadFile(path, &n);
    if (!data) data = SDL_strdup("");
    return data;
}

static int wlcCount(const char *hay, const char *needle) {
    int count = 0;
    size_t len = strlen(needle);
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) {
        count++;
        p += len;
    }
    return count;
}

/* Logging back to where test_main.c left it. */
static void wlcReset(void) {
    wb_log_shutdown();
    wb_log_test_set_dir(NULL);
    wb_log_set_console(true);
    SDL_unsetenv_unsafe("WINBOLO_LOG");
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_WARN);
}

/* Start logging with `spec` into this test's scratch directory. Fills
   logPath with the file wb_log opened. */
static bool wlcInit(const char *spec, char *logPath, size_t logPathSz) {
    char dir[1024];
    const char *path;
    if (!utScratchPath(dir, sizeof dir, NULL)) return false;
    SDL_setenv_unsafe("WINBOLO_LOG", spec, 1);
    wb_log_test_set_dir(dir);
    if (!wb_log_init(NULL, NULL, "wb_log_console_test.log")) return false;
    path = wb_log_path();
    if (!path) return false;
    SDL_snprintf(logPath, logPathSz, "%s", path);
    return true;
}

/* ---------------------------------------------------------------- */
/* Cases                                                             */
/* ---------------------------------------------------------------- */

int run_wb_log_console_no_init(void) {
    char errPath[1024];
    char *err;
    bool ok;

    UT_ASSERT(utScratchPath(errPath, sizeof errPath, "stderr.txt"));
    UT_ASSERT(wb_log_path() == NULL);

    UT_ASSERT(wlcCaptureBegin(errPath));
    WB_CONSOLE_INFO(WB_LOG_CAT_NET, "[bothost] plain %d", 7);
    WB_CONSOLE_ERROR(WB_LOG_CAT_LUA, "second %s", "line");
    wlcCaptureEnd();

    err = wlcReadAll(errPath);
    ok = strcmp(err, "[bothost] plain 7\nsecond line\n") == 0;
    if (!ok) fprintf(stderr, "  stderr was: '%s'\n", err);
    SDL_free(err);
    UT_ASSERT_MSG(ok, "stderr must be the two lines exactly");
    return 0;
}

int run_wb_log_console_file(void) {
    char errPath[1024], logPath[1024];
    char *err, *log;
    int rc = 0;

    UT_ASSERT(utScratchPath(errPath, sizeof errPath, "stderr.txt"));
    if (!wlcInit("net=info", logPath, sizeof logPath)) {
        wlcReset();
        UT_FAIL("wb_log_init did not open a file in the scratch directory");
    }

    UT_ASSERT(wlcCaptureBegin(errPath));
    WB_CONSOLE_INFO(WB_LOG_CAT_NET, "net info line %d", 1);
    WB_CONSOLE_WARN(WB_LOG_CAT_NET, "net warn line %d", 2);
    /* SERVER is silent: not named in the spec. */
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "server error line %d", 3);
    wlcCaptureEnd();
    wlcReset();

    err = wlcReadAll(errPath);
    log = wlcReadAll(logPath);

    if (wlcCount(err, "net info line 1\n") != 1 ||
        wlcCount(err, "net warn line 2\n") != 1 ||
        wlcCount(err, "server error line 3\n") != 1) {
        fprintf(stderr, "FAIL: each line must be on stderr once; was '%s'\n",
                err);
        rc = 1;
    }
    if (wlcCount(log, "[NET     ] [INFO ] net info line 1\n") != 1 ||
        wlcCount(log, "[NET     ] [WARN ] net warn line 2\n") != 1) {
        fprintf(stderr, "FAIL: NET lines missing from the file; was '%s'\n",
                log);
        rc = 1;
    }
    if (wlcCount(log, "server error line 3") != 0) {
        fprintf(stderr, "FAIL: silent SERVER line reached the file\n");
        rc = 1;
    }
    SDL_free(err);
    SDL_free(log);
    return rc;
}

int run_wb_log_console_off(void) {
    char errPath[1024], logPath[1024];
    char *err, *log;
    int rc = 0;

    UT_ASSERT(wb_log_console_enabled());
    UT_ASSERT(utScratchPath(errPath, sizeof errPath, "stderr.txt"));
    if (!wlcInit("*=info", logPath, sizeof logPath)) {
        wlcReset();
        UT_FAIL("wb_log_init did not open a file in the scratch directory");
    }

    wb_log_set_console(false);
    UT_ASSERT(!wb_log_console_enabled());
    UT_ASSERT(wlcCaptureBegin(errPath));
    WB_CONSOLE_INFO(WB_LOG_CAT_NET, "quiet info");
    WB_CONSOLE_WARN(WB_LOG_CAT_NET, "quiet warn");
    WB_CONSOLE_ERROR(WB_LOG_CAT_NET, "loud error");
    wlcCaptureEnd();
    wlcReset();
    UT_ASSERT(wb_log_console_enabled());

    err = wlcReadAll(errPath);
    log = wlcReadAll(logPath);
    if (wlcCount(err, "quiet info") != 0 || wlcCount(err, "quiet warn") != 0) {
        fprintf(stderr, "FAIL: lines below ERROR printed with the console "
                        "off; stderr was '%s'\n", err);
        rc = 1;
    }
    if (wlcCount(err, "loud error\n") != 1) {
        fprintf(stderr, "FAIL: ERROR line missing with the console off\n");
        rc = 1;
    }
    if (wlcCount(log, "[INFO ] quiet info\n") != 1 ||
        wlcCount(log, "[WARN ] quiet warn\n") != 1 ||
        wlcCount(log, "[ERROR] loud error\n") != 1) {
        fprintf(stderr, "FAIL: the file must have all three lines; was '%s'\n",
                log);
        rc = 1;
    }
    SDL_free(err);
    SDL_free(log);
    return rc;
}

/* With the console off, a WB_LOG_* line (through SDL) follows the same rule
   as a wb_log_console line: below ERROR it is in the file only. */
int run_wb_log_console_off_sdl(void) {
    char errPath[1024], logPath[1024];
    char *err, *log;
    int rc = 0;

    UT_ASSERT(utScratchPath(errPath, sizeof errPath, "stderr.txt"));
    wb_log_set_console(false);
    UT_ASSERT(wlcCaptureBegin(errPath));
    if (!wlcInit("*=info", logPath, sizeof logPath)) {
        wlcCaptureEnd();
        wlcReset();
        UT_FAIL("wb_log_init did not open a file in the scratch directory");
    }
    SDL_LogInfo(WB_LOG_CAT_NET, "sdl quiet info");
    SDL_LogWarn(WB_LOG_CAT_NET, "sdl quiet warn");
    SDL_LogError(WB_LOG_CAT_NET, "sdl loud error");
    wb_log_shutdown();
    wlcCaptureEnd();
    wlcReset();

    err = wlcReadAll(errPath);
    log = wlcReadAll(logPath);
    if (wlcCount(err, "sdl quiet info") != 0 ||
        wlcCount(err, "sdl quiet warn") != 0 ||
        wlcCount(err, "wb_log: session") != 0) {
        fprintf(stderr, "FAIL: lines below ERROR printed with the console "
                        "off; stderr was '%s'\n", err);
        rc = 1;
    }
    if (wlcCount(err, "sdl loud error") != 1) {
        fprintf(stderr, "FAIL: ERROR line missing with the console off; "
                        "stderr was '%s'\n", err);
        rc = 1;
    }
    if (wlcCount(log, "[INFO ] sdl quiet info\n") != 1 ||
        wlcCount(log, "[WARN ] sdl quiet warn\n") != 1 ||
        wlcCount(log, "[ERROR] sdl loud error\n") != 1 ||
        wlcCount(log, "wb_log: session start") != 1 ||
        wlcCount(log, "wb_log: session end\n") != 1) {
        fprintf(stderr, "FAIL: the file must have every line; was '%s'\n",
                log);
        rc = 1;
    }
    SDL_free(err);
    SDL_free(log);
    return rc;
}

/* A program with WINBOLO_LOG unset prints nothing at shutdown, also when
   SDL_Quit has put the log priorities back at SDL's defaults first, as it
   has when wb_log_shutdown runs from atexit. */
int run_wb_log_shutdown_silent(void) {
    char errPath[1024];
    char *err;
    bool ok;

    UT_ASSERT(utScratchPath(errPath, sizeof errPath, "stderr.txt"));
    SDL_unsetenv_unsafe("WINBOLO_LOG");
    UT_ASSERT(!wb_log_init(NULL, NULL, "wb_log_console_test.log"));
    SDL_ResetLogPriorities();

    UT_ASSERT(wlcCaptureBegin(errPath));
    wb_log_shutdown();
    wlcCaptureEnd();
    wlcReset();

    err = wlcReadAll(errPath);
    ok = err[0] == '\0';
    if (!ok) fprintf(stderr, "  stderr was: '%s'\n", err);
    SDL_free(err);
    UT_ASSERT_MSG(ok, "shutdown printed a line with WINBOLO_LOG unset");
    return 0;
}

int run_wb_log_console_libc_format(void) {
    char errPath[1024];
    char expect[256];
    char *err;
    bool ok;

    /* SDL_vsnprintf truncates %.0f, has no %e, and prints %g without an
       exponent; the C library's text is what fprintf printed. */
    snprintf(expect, sizeof expect, "%g %e %.0f %.1f %5.2f|%-4d|%zu\n",
             1.5e-7, 12345.678, 2.7, 0.25, 3.14159, 42, (size_t)9);
    UT_ASSERT(utScratchPath(errPath, sizeof errPath, "stderr.txt"));
    UT_ASSERT(wlcCaptureBegin(errPath));
    WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "%g %e %.0f %.1f %5.2f|%-4d|%zu",
                    1.5e-7, 12345.678, 2.7, 0.25, 3.14159, 42, (size_t)9);
    wlcCaptureEnd();

    err = wlcReadAll(errPath);
    ok = strcmp(err, expect) == 0;
    if (!ok) fprintf(stderr, "  stderr was: '%s' expected '%s'\n", err, expect);
    SDL_free(err);
    UT_ASSERT_MSG(ok, "stderr must match the C library's formatting");
    return 0;
}

int run_wb_log_console_long(void) {
    enum { LONG_LEN = 5000 };
    char errPath[1024], logPath[1024];
    char *body, *expectErr, *expectLog, *err, *log;
    int rc = 0;

    UT_ASSERT(utScratchPath(errPath, sizeof errPath, "stderr.txt"));
    body = (char *)SDL_malloc(LONG_LEN + 1);
    expectErr = (char *)SDL_malloc(LONG_LEN + 64);
    expectLog = (char *)SDL_malloc(LONG_LEN + 64);
    UT_ASSERT(body && expectErr && expectLog);
    for (int i = 0; i < LONG_LEN; ++i) body[i] = (char)('a' + i % 26);
    body[LONG_LEN] = '\0';
    SDL_snprintf(expectErr, LONG_LEN + 64, "start %s end\n", body);
    SDL_snprintf(expectLog, LONG_LEN + 64, "[INFO ] start %s end\n", body);

    if (!wlcInit("lua=info", logPath, sizeof logPath)) {
        wlcReset();
        SDL_free(body);
        SDL_free(expectErr);
        SDL_free(expectLog);
        UT_FAIL("wb_log_init did not open a file in the scratch directory");
    }
    UT_ASSERT(wlcCaptureBegin(errPath));
    WB_CONSOLE_INFO(WB_LOG_CAT_LUA, "start %s end", body);
    wlcCaptureEnd();
    wlcReset();

    err = wlcReadAll(errPath);
    log = wlcReadAll(logPath);
    if (strcmp(err, expectErr) != 0) {
        fprintf(stderr, "FAIL: long line on stderr is %u bytes, expected %u\n",
                (unsigned)strlen(err), (unsigned)strlen(expectErr));
        rc = 1;
    }
    if (wlcCount(log, expectLog) != 1) {
        fprintf(stderr, "FAIL: long line not whole in the file\n");
        rc = 1;
    }
    SDL_free(err);
    SDL_free(log);
    SDL_free(body);
    SDL_free(expectErr);
    SDL_free(expectLog);
    return rc;
}
