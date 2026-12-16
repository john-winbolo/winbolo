/*
 * The POSIX spawn of the Bot Host child (bothost_child_posix.c): how the
 * game learns that a child in the sandbox did not start.
 *
 *   1. review652_spawn_missing_exe: a sandboxed spawn of a program that is
 *      not there fails at once: no process record, a "did not start" reason
 *      with the step of the failed exec (20), not a sandbox failure, and
 *      well inside the status pipe's time limit.
 *   2. review652_spawn_fast_exit_started: a program that runs and ends at
 *      once still counts as started. Its exec closed the status pipe with
 *      no byte, which is the normal start; only a byte means a failure.
 *
 * Neither enters the sandbox itself: the first child never reaches its
 * program, and the second program (true) never calls the macOS sandbox.
 * On Linux with no Landlock the sandboxed spawn is refused before the
 * fork, so both tests pass with a note there. Windows: nothing to test.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../src/bothost_child/bothost_child.h"
#include "test_harness.h"

#ifndef _WIN32
#include <unistd.h>

/* The spawn under test waits at most this long for the exec. */
#define REVIEW652_STATUS_LIMIT_MS 10000u

/* True when this computer can spawn a child with the sandbox flag. */
static bool review652CanSandbox(void) {
#if defined(__linux__)
    return botHostChildLandlockAbi() >= 1;
#else
    return true;
#endif
}
#endif

int run_review652_spawn_missing_exe(void) {
#ifdef _WIN32
    printf("    (the POSIX spawn only: nothing to test here)\n");
    return 0;
#else
    const char *exe = "/nonexistent-winbolo-review652/WinBoloBotHost";
    const char *argv[3];
    BotHostChildSandbox sb;
    BotHostChildProc *p;
    char err[256];
    bool sandboxFailed = true;
    uint32_t start, took;

    if (!review652CanSandbox()) {
        printf("    (no Landlock here: no sandboxed spawn to test)\n");
        return 0;
    }
    argv[0] = exe;
    argv[1] = "--test-sleep-ms";
    argv[2] = NULL;
    memset(&sb, 0, sizeof(sb));
    sb.on = true;
    err[0] = '\0';
    start = (uint32_t)SDL_GetTicks();
    p = botHostChildSpawn(exe, argv, NULL, &sb, NULL, err, sizeof(err),
                          &sandboxFailed);
    took = (uint32_t)SDL_GetTicks() - start;
    if (p != NULL) botHostChildFree(p);
    UT_ASSERT_MSG(p == NULL, "a missing program counted as started");
    UT_ASSERT_MSG(strstr(err, "did not start") != NULL &&
                      strstr(err, "step 20") != NULL,
                  "err [%s]", err);
    UT_ASSERT_MSG(!sandboxFailed, "a failed exec is not a sandbox failure");
    UT_ASSERT_MSG(took < REVIEW652_STATUS_LIMIT_MS / 2u, "took %u ms",
                  (unsigned)took);
    return 0;
#endif
}

int run_review652_spawn_fast_exit_started(void) {
#ifdef _WIN32
    printf("    (the POSIX spawn only: nothing to test here)\n");
    return 0;
#else
    static const char *const trues[] = { "/usr/bin/true", "/bin/true" };
    const char *exe = NULL;
    const char *argv[2];
    BotHostChildSandbox sb;
    BotHostChildProc *p;
    char err[256];
    bool sandboxFailed = true;
    int code = 99;
    size_t i;
    uint32_t start, took;

    if (!review652CanSandbox()) {
        printf("    (no Landlock here: no sandboxed spawn to test)\n");
        return 0;
    }
    for (i = 0; i < sizeof(trues) / sizeof(trues[0]); i++) {
        if (access(trues[i], X_OK) == 0) {
            exe = trues[i];
            break;
        }
    }
    UT_ASSERT_MSG(exe != NULL, "no true program on this computer");
    argv[0] = exe;
    argv[1] = NULL;
    memset(&sb, 0, sizeof(sb));
    sb.on = true;
    err[0] = '\0';
    start = (uint32_t)SDL_GetTicks();
    p = botHostChildSpawn(exe, argv, NULL, &sb, NULL, err, sizeof(err),
                          &sandboxFailed);
    took = (uint32_t)SDL_GetTicks() - start;
    UT_ASSERT_MSG(p != NULL, "a program that ran did not count as started: "
                             "[%s]", err);
    UT_ASSERT(!sandboxFailed);
    UT_ASSERT_MSG(took < REVIEW652_STATUS_LIMIT_MS / 2u, "took %u ms",
                  (unsigned)took);
    if (!botHostChildWait(p, 5000, &code)) {
        botHostChildFree(p);
        UT_ASSERT_MSG(false, "true did not end in 5 s");
    }
    botHostChildFree(p);
    UT_ASSERT_MSG(code == 0, "exit %d", code);
    return 0;
#endif
}
