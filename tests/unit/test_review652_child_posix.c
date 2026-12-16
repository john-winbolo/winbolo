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
 *   3. review652_spawn_nowait_status: the spawn the game uses does not
 *      wait for the child. For the missing program it gives a process
 *      record at once, and botHostChildStartStatus then says "failed, step
 *      20"; for true it says "started". The status call never waits.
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

/* Asks the start status until it is known, for at most 5 s. */
#ifndef _WIN32
static int review652AwaitStatus(BotHostChildProc *p, unsigned char *step,
                                uint32_t *longestCallMs) {
    uint32_t start = (uint32_t)SDL_GetTicks();
    int r = 0;
    *longestCallMs = 0;
    while (r == 0 && (uint32_t)SDL_GetTicks() - start < 5000u) {
        uint32_t t0 = (uint32_t)SDL_GetTicks(), took;
        r = botHostChildStartStatus(p, step);
        took = (uint32_t)SDL_GetTicks() - t0;
        if (took > *longestCallMs) *longestCallMs = took;
        if (r == 0) SDL_Delay(2);
    }
    return r;
}
#endif

int run_review652_spawn_nowait_status(void) {
#ifdef _WIN32
    printf("    (the POSIX spawn only: nothing to test here)\n");
    return 0;
#else
    static const char *const trues[] = { "/usr/bin/true", "/bin/true" };
    const char *missing = "/nonexistent-winbolo-review652/WinBoloBotHost";
    const char *exe = NULL;
    const char *argv[2];
    BotHostChildSandbox sb;
    BotHostChildProc *p;
    char err[256];
    unsigned char step = 99;
    uint32_t start, took, longest = 0;
    int r, code = 99;
    size_t i;

    /* With no child: started. */
    UT_ASSERT(botHostChildStartStatus(NULL, &step) == 1);
    UT_ASSERT(step == 0);
    if (!review652CanSandbox()) {
        printf("    (no Landlock here: no sandboxed spawn to test)\n");
        return 0;
    }
    memset(&sb, 0, sizeof(sb));
    sb.on = true;

    /* A program that is not there. */
    argv[0] = missing;
    argv[1] = NULL;
    err[0] = '\0';
    start = (uint32_t)SDL_GetTicks();
    p = botHostChildSpawnNoWait(missing, argv, NULL, &sb, NULL, err,
                                sizeof(err));
    took = (uint32_t)SDL_GetTicks() - start;
    UT_ASSERT_MSG(p != NULL, "no process record: [%s]", err);
    r = review652AwaitStatus(p, &step, &longest);
    botHostChildFree(p);
    UT_ASSERT_MSG(took < 1000u, "the spawn took %u ms", (unsigned)took);
    UT_ASSERT_MSG(r == -1, "status %d for a missing program", r);
    UT_ASSERT_MSG(step == 20, "step %u", (unsigned)step);
    UT_ASSERT_MSG(longest < 200u, "a status call took %u ms",
                  (unsigned)longest);

    /* A program that runs. */
    for (i = 0; i < sizeof(trues) / sizeof(trues[0]); i++) {
        if (access(trues[i], X_OK) == 0) {
            exe = trues[i];
            break;
        }
    }
    UT_ASSERT_MSG(exe != NULL, "no true program on this computer");
    argv[0] = exe;
    err[0] = '\0';
    p = botHostChildSpawnNoWait(exe, argv, NULL, &sb, NULL, err, sizeof(err));
    UT_ASSERT_MSG(p != NULL, "no process record: [%s]", err);
    step = 99;
    r = review652AwaitStatus(p, &step, &longest);
    if (r != 1) {
        botHostChildFree(p);
        UT_ASSERT_MSG(false, "status %d (step %u) for a program that ran", r,
                      (unsigned)step);
    }
    /* Known now: each later call says started, at once. */
    UT_ASSERT(botHostChildStartStatus(p, &step) == 1);
    if (!botHostChildWait(p, 5000, &code)) {
        botHostChildFree(p);
        UT_ASSERT_MSG(false, "true did not end in 5 s");
    }
    botHostChildFree(p);
    UT_ASSERT_MSG(longest < 200u, "a status call took %u ms",
                  (unsigned)longest);

    /* A child of the waiting spawn: started, no status left to read. */
    p = botHostChildSpawn(exe, argv, NULL, &sb, NULL, err, sizeof(err), NULL);
    UT_ASSERT_MSG(p != NULL, "spawn: [%s]", err);
    r = botHostChildStartStatus(p, &step);
    (void)botHostChildWait(p, 5000, &code);
    botHostChildFree(p);
    UT_ASSERT(r == 1);
    return 0;
#endif
}
