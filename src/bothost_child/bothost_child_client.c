/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The built-in Bot Host as a child process: the game's side
 * (bothost_child.h). One child at a time, on the main thread.
 *
 * It starts WinBoloBotHost --embed-child with the settings the in-process
 * host would use, sends it the ticket and the player's answers, reads its
 * status lines, and stops it: "quit" and a closed stdin first, the job (or
 * SIGKILL to this child only) last.
 *
 * In the file sandbox (the default) it also gives the child the CPU
 * counters (which the child may not read), answers the same-computer salts
 * the child is sent (the machine id stays in this program), and runs the
 * relay for its datagrams. When
 * the sandbox cannot be set up, or a sandboxed child fails in any other
 * way, no bots run for that game: the host does not run in this program
 * in its place, because that would run the brains with no OS sandbox at
 * all (botHostChildFailRule). The sandbox's folders (the grants and, on
 * Windows, the copy of the program) are made ready on a thread, so the
 * game's frame does not wait for them.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bothost_child.h"
#include "machine_cpu_free.h"
#include "machine_id.h"
#include "../common/wb_log.h"

#define CHILD_EVENT(...)                                                   \
    do {                                                                   \
        fprintf(stderr, __VA_ARGS__);                                      \
        fputc('\n', stderr);                                               \
        WB_LOG_INFO(WB_LOG_CAT_NET, __VA_ARGS__);                          \
    } while (0)

/* How long a child told to stop ("quit") has to end by itself, so it can
 * tell the server it leaves (a kill would make the server wait for its
 * time-out instead). No caller waits for it: the stop returns at once and
 * botHostChildClientPoll kills the child when this time is over. Only the
 * program's exit waits, at most this long (childReapAtExit). */
#define CHILD_STOP_WAIT_MS 2000u
/* Logs kept: the log, then .1 to .3 (the older runs). */
#define CHILD_LOGS_KEPT 3
/* The CPU counters go to a sandboxed child this often. */
#define CHILD_CPU_EVERY_MS 1000u
/* The child's memory is looked at this often (botHostChildOverMemory). */
#define CHILD_MEM_EVERY_MS 1000u

static BotHostChildProc  *childProc;
static BotHostChildStatus childStatus;
/* The sandboxed child has not yet said that it started its program
 * (botHostChildStartStatus, asked in the poll). */
static bool childStarting;
static bool               childHello;
static bool               childEnded;
static int                childExitCode;
static BotHostChildEnd    childEnd;
static bool               childOfficialWanted;
static bool               childTableWanted;
static int                childMax;
static int                childReserve;
/* The client's frame time (botHostChildClientSetFrameUs), and the last one
 * the running child was sent. */
static int                childFrameUs;
static bool               childFrameSent;
static int                childFrameSentUs;
static uint32_t           childFrameSentMs;
static char               childLine[512];
static size_t             childLineLen;
static bool               childSandboxed;
static BotHostRelay      *childRelay;
static uint32_t           childCpuSentMs;
static uint32_t           childMemCheckMs;
static uint32_t           childStartMs;
/* When its hello or its last status line came (botHostChildStatusLate). */
static uint32_t           childStatusMs;
static int                childSaltLines;
static bool               childLastSandboxed;
/* The dedicated server's own child (BotHostChildParams.dsChild): a
 * failure line says the server runs its bots itself, not "no bots". */
static bool               childForServer;
static char               childFailWhy[256];

/* Stopped children that had not ended at their stop: each is freed, with
 * its relay, once it ended (botHostChildClientPoll), so a stop never waits
 * on the caller's thread. A child told to "quit" has killDue: the poll
 * kills it at killAtMs if it still runs then. */
#define CHILD_REAP_MAX 4
typedef struct {
    BotHostChildProc *proc;
    BotHostRelay     *relay;
    bool              killDue;
    uint32_t          killAtMs;
} ChildReap;
static ChildReap childReaps[CHILD_REAP_MAX];

/* The stopped children that did not fit in the list above (several
 * stopped at once), kept the same way. Each record and its handles stay
 * allocated on purpose (never freed while the child may run);
 * botHostChildClientPoll frees one once it ended (on POSIX it is reaped
 * then). */
typedef struct ChildLost {
    BotHostChildProc *proc;
    BotHostRelay     *relay;
    bool              killDue;
    uint32_t          killAtMs;
    struct ChildLost *next;
} ChildLost;
static ChildLost *childLost;

/* False when no node could be allocated. */
static bool childLoseAdd(BotHostChildProc *proc, BotHostRelay *relay,
                         bool killDue, uint32_t killAtMs) {
    ChildLost *n = (ChildLost *)malloc(sizeof(*n));
    if (n == NULL) return false;
    n->proc = proc;
    n->relay = relay;
    n->killDue = killDue;
    n->killAtMs = killAtMs;
    n->next = childLost;
    childLost = n;
    return true;
}

/* Keeps a stopped child that still runs until it ended: in the list, else
 * in the lost list. False when neither has room. */
static bool childKeep(BotHostChildProc *proc, BotHostRelay *relay,
                      bool killDue, uint32_t killAtMs) {
    int i;
    for (i = 0; i < CHILD_REAP_MAX; i++) {
        if (childReaps[i].proc == NULL) {
            childReaps[i].proc = proc;
            childReaps[i].relay = relay;
            childReaps[i].killDue = killDue;
            childReaps[i].killAtMs = killAtMs;
            return true;
        }
    }
    return childLoseAdd(proc, relay, killDue, killAtMs);
}

bool botHostChildFindExe(char *out, size_t outSize) {
#ifdef _WIN32
    static const char name[] = "WinBoloBotHost.exe";
#else
    static const char name[] = "WinBoloBotHost";
#endif
    static const char *const subdirs[] = {
        "",
#ifdef __APPLE__
        /* In an app bundle SDL_GetBasePath is Contents/Resources. */
        "../MacOS/",
#endif
    };
    const char *base = SDL_GetBasePath();
    size_t i;
    if (base == NULL || out == NULL || outSize == 0) return false;
    for (i = 0; i < sizeof(subdirs) / sizeof(subdirs[0]); i++) {
        SDL_PathInfo pi;
        SDL_snprintf(out, outSize, "%s%s%s", base, subdirs[i], name);
        if (SDL_GetPathInfo(out, &pi) && pi.type == SDL_PATHTYPE_FILE) {
            /* Without the ".." the program's folder ends in
             * ".app/Contents/MacOS", so childSandboxPaths gives the child
             * the bundle's Contents folder to read. With it the child was
             * given the MacOS folder only, did not find Brains in
             * Resources, and ran no bot. */
            botHostChildCleanPath(out, outSize);
            return true;
        }
    }
    out[0] = '\0';
    return false;
}

void botHostChildLogPath(char *out, size_t outSize) {
    const char *env = SDL_getenv("WINBOLO_BOTHOST_CHILD_LOG");
    char *pref;
    if (env != NULL && env[0] != '\0') {
        SDL_strlcpy(out, env, outSize);
        return;
    }
    pref = SDL_GetPrefPath("WinBolo", "WinBolo");
    if (pref != NULL) {
        SDL_snprintf(out, outSize, "%sbothost-child.log", pref);
        SDL_free(pref);
    } else {
        SDL_strlcpy(out, "bothost-child.log", outSize);
    }
}

/* The log, then .1 to .3: each start moves them one on. */
static void childRotateLogs(const char *log) {
    char from[1100], to[1100];
    int i;
    SDL_snprintf(to, sizeof(to), "%s.%d", log, CHILD_LOGS_KEPT);
    (void)SDL_RemovePath(to);
    for (i = CHILD_LOGS_KEPT - 1; i >= 0; i--) {
        if (i == 0) {
            SDL_strlcpy(from, log, sizeof(from));
        } else {
            SDL_snprintf(from, sizeof(from), "%s.%d", log, i);
        }
        SDL_snprintf(to, sizeof(to), "%s.%d", log, i + 1);
        (void)SDL_RenamePath(from, to);
    }
}

/* The folder of a file's path, with no separator at the end. */
static void childDirOf(const char *path, char *out, size_t outSize) {
    size_t n;
    SDL_strlcpy(out, path, outSize);
    n = strlen(out);
    while (n > 0 && out[n - 1] != '/' && out[n - 1] != '\\') n--;
    while (n > 1 && (out[n - 1] == '/' || out[n - 1] == '\\')) n--;
    out[n] = '\0';
}

#ifdef _WIN32
/* Where the copy of the program goes when its own folder cannot be
 * granted (Program Files, Steam): one folder per install, in the user's
 * LocalAppData. WINBOLO_BOTHOST_RUN_DIR names another (the tests). */
static bool childRunDir(char *out, size_t outSize) {
    const char *env = SDL_getenv("WINBOLO_BOTHOST_RUN_DIR");
    const char *local = SDL_getenv("LOCALAPPDATA");
    char name[96];
    if (env != NULL && env[0] != '\0') {
        SDL_strlcpy(out, env, outSize);
        return true;
    }
    if (local == NULL || local[0] == '\0') return false;
    botHostChildContainerName(name, sizeof(name));
    /* "WinBolo.BotHost.<hash>": the hash names the install. */
    SDL_snprintf(out, outSize, "%s\\WinBolo\\BotHostRun-%s", local,
                 strrchr(name, '.') != NULL ? strrchr(name, '.') + 1 : name);
    return true;
}

/* Copies the program, its DLLs and its brains to runDir; the new exe's
 * path in exeOut. */
static bool childCopyProgram(const char *exeDir, const char *exe,
                             const char *runDir, char *exeOut,
                             size_t exeOutSize) {
    static const char *const brainDirs[] = { "Brains", "brains" };
    char src[1100], dst[1100];
    const char *name = exe + strlen(exeDir);
    size_t i;
    while (*name == '/' || *name == '\\') name++;
    if (!SDL_CreateDirectory(runDir)) return false;
    /* Only what the child needs from the top folder: its exe and the
     * DLLs; then the brains. Not the game's data (maps, sounds, skins). */
    if (!botHostChildCopyProgramFiles(exeDir, runDir, name)) return false;
    for (i = 0; i < sizeof(brainDirs) / sizeof(brainDirs[0]); i++) {
        SDL_PathInfo pi;
        SDL_snprintf(src, sizeof(src), "%s\\%s", exeDir, brainDirs[i]);
        if (!SDL_GetPathInfo(src, &pi) || pi.type != SDL_PATHTYPE_DIRECTORY) {
            continue;
        }
        SDL_snprintf(dst, sizeof(dst), "%s\\%s", runDir, brainDirs[i]);
        if (!botHostChildCopyTree(src, dst, true)) return false;
        break;
    }
    SDL_snprintf(exeOut, exeOutSize, "%s\\%s", runDir, name);
    return true;
}
#endif

static void childReset(void) {
    memset(&childStatus, 0, sizeof(childStatus));
    childHello = false;
    childEnded = false;
    childExitCode = 0;
    childEnd = BOT_HOST_CHILD_RUNS;
    childLineLen = 0;
    childSandboxed = false;
    childCpuSentMs = 0;
    childMemCheckMs = 0;
    childStartMs = 0;
    childStatusMs = 0;
    childSaltLines = 0;
    childStarting = false;
}

/* The relay's counts go to the log, and its threads end (its child ended,
 * so the relay's reader ends). */
static void childRelayEnd(BotHostRelay *relay) {
    unsigned long toServer, fromServer, refused;
    unsigned long overLimit;
    if (relay == NULL) return;
    botHostRelayCounts(relay, &toServer, &fromServer, &refused);
    overLimit = botHostRelayOverLimit(relay);
    botHostRelayStop(relay);
    CHILD_EVENT("[bothost] the relay passed %lu datagrams to the server "
                "and %lu from it, and refused %lu, and dropped %lu over "
                "its bytes a second", toServer, fromServer, refused,
                overLimit);
}

/* A stopped child (killed, or ended): freed now when it ended, else kept
 * until botHostChildClientPoll sees its end. */
static void childRelease(BotHostChildProc *proc, BotHostRelay *relay) {
    if (proc != NULL && botHostChildAlive(proc, NULL)) {
        if (childKeep(proc, relay, false, 0)) {
            CHILD_EVENT("[bothost] the Bot Host child (pid %lu) has not "
                        "ended %u ms after its kill: it is freed when it "
                        "ends", botHostChildPid(proc),
                        (unsigned)BOT_HOST_CHILD_KILL_WAIT_MS);
            return;
        }
        /* No memory for a record (this only): the child is killed again
         * and waited for, at most BOT_HOST_CHILD_KILL_WAIT_MAX_MS, so it
         * is not freed while it runs. When it still runs after that, its
         * record, handles and relay are left allocated and never freed. */
        if (!botHostChildKillWait(proc)) {
            CHILD_EVENT("[bothost] the Bot Host child (pid %lu) is lost: "
                        "it still runs %u ms after a second kill, and "
                        "there is no memory to keep it; it is left as it "
                        "is", botHostChildPid(proc),
                        (unsigned)BOT_HOST_CHILD_KILL_WAIT_MAX_MS);
            return;
        }
    }
    childRelayEnd(relay);
    botHostChildFree(proc);
}

/* One kept child: a child told to quit that still runs at its time is
 * killed now (it never waits more than BOT_HOST_CHILD_KILL_WAIT_MS here).
 * True when it ended, and may be freed. */
static bool childReapOne(BotHostChildProc *proc, bool *killDue,
                         uint32_t killAtMs, uint32_t now) {
    if (!botHostChildAlive(proc, NULL)) return true;
    if (*killDue) {
        char discard[512];
        int guard = 0;
        /* Its last lines are not used; read so that a full pipe does not
         * keep it from its end. */
        while (guard++ < 8 &&
               botHostChildRead(proc, discard, sizeof(discard)) > 0) {
        }
        if ((int32_t)(now - killAtMs) >= 0) {
            CHILD_EVENT("[bothost] the Bot Host child (pid %lu) did not "
                        "stop in %u ms: it is ended", botHostChildPid(proc),
                        (unsigned)CHILD_STOP_WAIT_MS);
            *killDue = false;
            (void)botHostChildKill(proc);
        }
    }
    return !botHostChildAlive(proc, NULL);
}

/* Frees each kept child that ended, and kills each one told to quit that
 * did not end in its time. */
static void childReapPoll(void) {
    int i;
    uint32_t now = (uint32_t)SDL_GetTicks();
    for (i = 0; i < CHILD_REAP_MAX; i++) {
        BotHostChildProc *proc = childReaps[i].proc;
        int code = 0;
        if (proc == NULL ||
            !childReapOne(proc, &childReaps[i].killDue,
                          childReaps[i].killAtMs, now)) {
            continue;
        }
        (void)botHostChildAlive(proc, &code);
        CHILD_EVENT("[bothost] the stopped Bot Host child (pid %lu) ended "
                    "(exit code %d)", botHostChildPid(proc), code);
        childRelayEnd(childReaps[i].relay);
        botHostChildFree(proc);
        childReaps[i].proc = NULL;
        childReaps[i].relay = NULL;
        childReaps[i].killDue = false;
    }
    {
        ChildLost **at = &childLost;
        while (*at != NULL) {
            ChildLost *n = *at;
            if (!childReapOne(n->proc, &n->killDue, n->killAtMs, now)) {
                at = &n->next;
                continue;
            }
            CHILD_EVENT("[bothost] the lost Bot Host child (pid %lu) ended",
                        botHostChildPid(n->proc));
            childRelayEnd(n->relay);
            botHostChildFree(n->proc);
            *at = n->next;
            free(n);
        }
    }
}

/* At the program's exit (atexit): no child may run on after it. The
 * Windows job and Linux's PR_SET_PDEATHSIG end a child when the program
 * crashes; on macOS only this does at a normal exit (a child that does
 * not read its closed stdin would run on). A child told to quit has the
 * rest of its CHILD_STOP_WAIT_MS to end by itself, then every one still
 * running is killed. Nothing is freed: the relays' threads may still run,
 * and the process ends. A program that ends with _Exit does not come
 * here. */
static void childReapAtExit(void) {
    int i;
    ChildLost *n;
    if (childProc != NULL && !childEnded) (void)botHostChildKill(childProc);
    for (i = 0; i < CHILD_REAP_MAX; i++) {
        BotHostChildProc *proc = childReaps[i].proc;
        if (proc == NULL) continue;
        if (childReaps[i].killDue) {
            int32_t left = (int32_t)(childReaps[i].killAtMs -
                                     (uint32_t)SDL_GetTicks());
            if (left > 0) (void)botHostChildWait(proc, (uint32_t)left, NULL);
        }
        if (botHostChildAlive(proc, NULL)) (void)botHostChildKill(proc);
    }
    for (n = childLost; n != NULL; n = n->next) {
        if (n->killDue) {
            int32_t left = (int32_t)(n->killAtMs - (uint32_t)SDL_GetTicks());
            if (left > 0) (void)botHostChildWait(n->proc, (uint32_t)left, NULL);
        }
        if (botHostChildAlive(n->proc, NULL)) (void)botHostChildKill(n->proc);
    }
}
static bool childAtExitSet;

/* One line to the child. The write never waits; when it fails and the
 * child still runs, the child does not read its stdin: it is stuck. It is
 * ended, and counts as a crash (so the restart rule applies), unless the
 * game already gave it another end. A child that already ended is left
 * to botHostChildClientPoll, which reads its exit code. */
static void childWrite(const char *line) {
    int code = 0;
    if (childProc == NULL || childEnded) return;
    if (botHostChildWriteLine(childProc, line)) return;
    if (!botHostChildAlive(childProc, &code)) return;
    if (childEnd == BOT_HOST_CHILD_RUNS) {
        CHILD_EVENT("[bothost] the Bot Host child does not read its input "
                    "(the pipe is full): it is ended");
        childEnd = BOT_HOST_CHILD_ENDED_CRASH;
    }
    botHostChildKill(childProc);
}

static void childSendCpu(void) {
    uint64_t idle, total;
    char line[80];
    if (!machineCpuFreeCounters(&idle, &total)) return;
    SDL_snprintf(line, sizeof(line), "cpu %llu %llu",
                 (unsigned long long)idle, (unsigned long long)total);
    childWrite(line);
}

/* The sandbox's paths for the child at exe: its folder and the env's
 * install folder read, the CPU speed file read, the cache read and
 * write. The strings live in store. */
typedef struct {
    char exeDir[1100];
    char install[1100];
    char cache[1100];
    char speed[1100];
} ChildSandboxPaths;

static void childSandboxPaths(const BotHostChildParams *p, const char *exe,
                              ChildSandboxPaths *store,
                              BotHostChildSandbox *sb) {
    const char *inst = SDL_getenv("WINBOLO_BOTHOST_INSTALL_DIR");
    SDL_memset(sb, 0, sizeof(*sb));
    sb->on = true;
    childDirOf(exe, store->exeDir, sizeof(store->exeDir));
    (void)botHostChildSandboxAdd(sb->readDirs, &sb->readDirCount,
                                 store->exeDir);
#ifdef __APPLE__
    {
        /* The bundle's Contents (Frameworks, Resources) next to MacOS,
         * and only in a bundle: see botHostChildBundleContents. */
        static char contents[1100];
        if (botHostChildBundleContents(store->exeDir, contents,
                                       sizeof(contents))) {
            (void)botHostChildSandboxAdd(sb->readDirs, &sb->readDirCount,
                                         contents);
        }
    }
#endif
    if (inst != NULL && inst[0] != '\0' && SDL_strcasecmp(inst, "none") != 0) {
        SDL_strlcpy(store->install, inst, sizeof(store->install));
        (void)botHostChildSandboxAdd(sb->readDirs, &sb->readDirCount,
                                     store->install);
    }
    SDL_strlcpy(store->cache, p->cacheDir, sizeof(store->cache));
    (void)botHostChildSandboxAdd(sb->writeDirs, &sb->writeDirCount,
                                 store->cache);
    if (p->cpuSpeedFile != NULL && p->cpuSpeedFile[0] != '\0') {
        SDL_strlcpy(store->speed, p->cpuSpeedFile, sizeof(store->speed));
        (void)botHostChildSandboxAdd(sb->readFiles, &sb->readFileCount,
                                     store->speed);
    }
}

/* After a failure: one line, why, and what the game does
 * (botHostChildFailRule). In the sandbox that is always no bots. */
static BotHostChildStart childFail(BotHostChildFail f, bool sandbox,
                                   const char *why) {
    BotHostChildStart how = botHostChildFailRule(f, sandbox);
    if (childForServer) {
        /* No line here: the server's one line (ds_bot_child.c) gives this
         * why and what it does. */
        SDL_strlcpy(childFailWhy, why != NULL ? why : "",
                    sizeof(childFailWhy));
    } else if (how == BOT_HOST_CHILD_START_NO_BOTS) {
        CHILD_EVENT("[bothost] the Bot Host child cannot run in its sandbox "
                    "(%s): no bots from this computer in this game", why);
    } else {
        CHILD_EVENT("[bothost] the Bot Host child cannot run (%s): the Bot "
                    "Host runs in this program (no sandbox)", why);
    }
    return how;
}

/* The sandbox's folders made ready on a thread: the grants (the first
 * grant on a folder goes through all of it) and, on Windows, the copy of
 * the program when its folder keeps its ACL. Done once for each set of
 * paths in a run; a later game with the same paths uses the result at
 * once. */
typedef struct {
    SDL_Thread       *thread;
    SDL_AtomicInt     done;
    bool              have;       /* a job ran or runs for these inputs */
    /* The inputs. */
    char              exe[1024];
    char              cacheDir[1100];
    char              speed[1100];
    char              install[1100];
    /* The results, valid once done. */
    bool              ok;
    char              why[512];
    char              note[1200]; /* a line for the log, or empty */
    char              runExe[1024];
    ChildSandboxPaths paths;
} ChildPrep;

static ChildPrep childPrep;

/* The sandbox of job: from its inputs (fromPaths false: the paths are
 * filled in), or from the paths the job left (the exe folder may be the
 * copy's). */
static void childPrepSandbox(const ChildPrep *job, BotHostChildSandbox *sb,
                             ChildSandboxPaths *paths, bool fromPaths) {
    BotHostChildParams q;
    if (!fromPaths) {
        memset(&q, 0, sizeof(q));
        q.cacheDir = job->cacheDir;
        q.cpuSpeedFile = job->speed[0] != '\0' ? job->speed : NULL;
        childSandboxPaths(&q, job->exe, paths, sb);
        return;
    }
    SDL_memset(sb, 0, sizeof(*sb));
    sb->on = true;
    (void)botHostChildSandboxAdd(sb->readDirs, &sb->readDirCount,
                                 paths->exeDir);
#ifdef __APPLE__
    {
        static char contents[1100];
        if (botHostChildBundleContents(paths->exeDir, contents,
                                       sizeof(contents))) {
            (void)botHostChildSandboxAdd(sb->readDirs, &sb->readDirCount,
                                         contents);
        }
    }
#endif
    if (paths->install[0] != '\0') {
        (void)botHostChildSandboxAdd(sb->readDirs, &sb->readDirCount,
                                     paths->install);
    }
    (void)botHostChildSandboxAdd(sb->writeDirs, &sb->writeDirCount,
                                 paths->cache);
    if (paths->speed[0] != '\0') {
        (void)botHostChildSandboxAdd(sb->readFiles, &sb->readFileCount,
                                     paths->speed);
    }
}

static int SDLCALL childPrepThread(void *arg) {
    ChildPrep *job = (ChildPrep *)arg;
    BotHostChildSandbox sb;
    unsigned readFailed = 0;

    job->ok = false;
    job->why[0] = '\0';
    job->note[0] = '\0';
    SDL_strlcpy(job->runExe, job->exe, sizeof(job->runExe));
    SDL_memset(&job->paths, 0, sizeof(job->paths));
    /* The cache must be there before its grant. */
    (void)SDL_CreateDirectory(job->cacheDir);
    childPrepSandbox(job, &sb, &job->paths, false);
    if (!botHostChildSandboxPrepare(&sb, &readFailed, job->why,
                                    sizeof(job->why))) {
        SDL_SetAtomicInt(&job->done, 1);
        return 0;
    }
#ifdef _WIN32
    if (readFailed & 1u) {
        /* The program's folder keeps its ACL (Program Files, Steam): run a
         * copy that the sandbox may read. */
        char runDir[1024], copyExe[1024];
        unsigned again = 0;
        if (!childRunDir(runDir, sizeof(runDir)) ||
            !childCopyProgram(job->paths.exeDir, job->exe, runDir, copyExe,
                              sizeof(copyExe))) {
            SDL_strlcpy(job->why, "the program could not be copied to a "
                                  "folder the sandbox may read",
                        sizeof(job->why));
            SDL_SetAtomicInt(&job->done, 1);
            return 0;
        }
        SDL_snprintf(job->note, sizeof(job->note),
                     "[bothost] the sandbox cannot read %s: the Bot Host "
                     "child runs from a copy in %s (only files that changed "
                     "are copied again)", job->paths.exeDir, runDir);
        SDL_strlcpy(job->runExe, copyExe, sizeof(job->runExe));
        SDL_strlcpy(job->paths.exeDir, runDir, sizeof(job->paths.exeDir));
        childPrepSandbox(job, &sb, &job->paths, true);
        if (!botHostChildSandboxPrepare(&sb, &again, job->why,
                                        sizeof(job->why))) {
            SDL_SetAtomicInt(&job->done, 1);
            return 0;
        }
        readFailed = again;
    }
#endif
    if (readFailed != 0) {
        SDL_strlcpy(job->why, "a folder the child reads cannot be granted",
                    sizeof(job->why));
    } else {
        job->ok = true;
    }
    SDL_SetAtomicInt(&job->done, 1);
    return 0;
}

/* START_WAIT while the job runs; STARTED (here: ready) when it is done
 * and ok; NO_BOTS, with its line, when it failed. */
static BotHostChildStart childPrepReady(const BotHostChildParams *p,
                                        const char *exe) {
    const char *inst = SDL_getenv("WINBOLO_BOTHOST_INSTALL_DIR");
    char install[1100], speed[1100];
    install[0] = '\0';
    if (inst != NULL && inst[0] != '\0' && SDL_strcasecmp(inst, "none") != 0) {
        SDL_strlcpy(install, inst, sizeof(install));
    }
    speed[0] = '\0';
    if (p->cpuSpeedFile != NULL) {
        SDL_strlcpy(speed, p->cpuSpeedFile, sizeof(speed));
    }
    if (childPrep.have &&
        (strcmp(childPrep.exe, exe) != 0 ||
         strcmp(childPrep.cacheDir, p->cacheDir) != 0 ||
         strcmp(childPrep.speed, speed) != 0 ||
         strcmp(childPrep.install, install) != 0)) {
        /* Other paths: a new job, once the old one ended. */
        if (!SDL_GetAtomicInt(&childPrep.done)) {
            return BOT_HOST_CHILD_START_WAIT;
        }
        if (childPrep.thread != NULL) SDL_WaitThread(childPrep.thread, NULL);
        childPrep.thread = NULL;
        childPrep.have = false;
    }
    if (!childPrep.have) {
        SDL_strlcpy(childPrep.exe, exe, sizeof(childPrep.exe));
        SDL_strlcpy(childPrep.cacheDir, p->cacheDir,
                    sizeof(childPrep.cacheDir));
        SDL_strlcpy(childPrep.speed, speed, sizeof(childPrep.speed));
        SDL_strlcpy(childPrep.install, install, sizeof(childPrep.install));
        SDL_SetAtomicInt(&childPrep.done, 0);
        childPrep.have = true;
        childPrep.thread = SDL_CreateThread(childPrepThread,
                                            "bothost-prepare", &childPrep);
        if (childPrep.thread == NULL) {
            /* No thread: the work is done here, once. */
            (void)childPrepThread(&childPrep);
        }
    }
    if (!SDL_GetAtomicInt(&childPrep.done)) return BOT_HOST_CHILD_START_WAIT;
    if (childPrep.thread != NULL) {
        SDL_WaitThread(childPrep.thread, NULL);
        childPrep.thread = NULL;
    }
    if (childPrep.note[0] != '\0') {
        CHILD_EVENT("%s", childPrep.note);
        childPrep.note[0] = '\0';
    }
    if (!childPrep.ok) {
        BotHostChildStart how = childFail(BOT_HOST_CHILD_FAIL_SANDBOX, true,
                                          childPrep.why);
        /* The next game tries again. */
        childPrep.have = false;
        return how;
    }
    return BOT_HOST_CHILD_STARTED;
}

BotHostChildStart botHostChildClientStart(const BotHostChildParams *p,
                                          const uint8_t *ticket,
                                          size_t ticketLen,
                                          const BotHostChildLimits *lim,
                                          int max, bool sandbox) {
    char exe[1024], log[1024], err[256], why[512];
    char argBuf[4096], line[160], maxLine[32];
    const char *argv[BOT_HOST_CHILD_MAX_ARGS];
    BotHostChildSandbox sb;

    if (childProc != NULL) botHostChildClientStop(true);
    childReset();
    childForServer = p->dsChild;
    childFailWhy[0] = '\0';
    /* While the prepare thread copies, the game asks again each frame:
     * no stat of the exe and no container profile call until it ends. */
    if (sandbox && childPrep.have && !SDL_GetAtomicInt(&childPrep.done)) {
        return BOT_HOST_CHILD_START_WAIT;
    }
    /* The sandboxed child has no network: the relay sends for it, and the
     * relay has IPv4 only. A server joined over IPv6 gets no bots from
     * here, said now, with no child started. */
    if (sandbox && !botHostChildHostIsIpv4(p->serverHost)) {
        const char *host = p->serverHost != NULL ? p->serverHost : "";
        if (strchr(host, ':') != NULL) {
            return childFail(BOT_HOST_CHILD_FAIL_RELAY, true,
                             "the Bot Host child cannot reach an IPv6 "
                             "server");
        }
        return childFail(BOT_HOST_CHILD_FAIL_RELAY, true,
                         "the Bot Host child can reach a server only by "
                         "its IPv4 address");
    }
    if (!botHostChildFindExe(exe, sizeof(exe))) {
        return childFail(BOT_HOST_CHILD_FAIL_NO_EXE, sandbox,
                         "no WinBoloBotHost next to this program");
    }
    SDL_memset(&sb, 0, sizeof(sb));
    if (sandbox) {
        BotHostChildStart ready;
        why[0] = '\0';
        if (!botHostChildSandboxAvailable(why, sizeof(why))) {
            return childFail(BOT_HOST_CHILD_FAIL_SANDBOX, true, why);
        }
        ready = childPrepReady(p, exe);
        if (ready != BOT_HOST_CHILD_STARTED) return ready;
        SDL_strlcpy(exe, childPrep.runExe, sizeof(exe));
        childPrepSandbox(&childPrep, &sb, &childPrep.paths, true);
    }
    if (botHostChildBuildArgs(p, exe, argBuf, sizeof(argBuf), argv,
                              BOT_HOST_CHILD_MAX_ARGS) < 0) {
        return childFail(BOT_HOST_CHILD_FAIL_ARGS, sandbox,
                         "the arguments are too long");
    }
    if (p->logPath != NULL && p->logPath[0] != '\0') {
        SDL_strlcpy(log, p->logPath, sizeof(log));
    } else {
        botHostChildLogPath(log, sizeof(log));
    }
    childRotateLogs(log);

    /* The spawn's sandboxFailed is not needed: in the sandbox a failure
     * at any step means no bots. */
    err[0] = '\0';
    childProc = botHostChildSpawnNoWait(exe, argv, lim, sandbox ? &sb : NULL,
                                        log, err, sizeof(err));
    if (childProc == NULL) {
        return childFail(BOT_HOST_CHILD_FAIL_SPAWN, sandbox,
                         err[0] != '\0' ? err : "the start failed");
    }
    if (!childAtExitSet) {
        /* Once: no child runs on after a normal exit of this program. */
        childAtExitSet = true;
        (void)atexit(childReapAtExit);
    }
    childSandboxed = sandbox;
    childLastSandboxed = sandbox;
    /* Whether it entered its sandbox and started its program is asked in
     * the poll: this function must not wait for a child. */
    childStarting = sandbox;
    childStartMs = (uint32_t)SDL_GetTicks();
    childMemCheckMs = childStartMs;
    if (sandbox) {
        childRelay = botHostRelayStart(childProc, p->serverHost,
                                       p->serverPort);
        if (!botHostRelayRunning(childRelay)) {
            /* A relay with a thread that did not start is kept with its
             * child until the child ended, as any stopped child: its
             * reader may wait on the child's pipe until then. */
            (void)botHostChildKill(childProc);
            childRelease(childProc, childRelay);
            childRelay = NULL;
            childProc = NULL;
            childReset();
            return childFail(BOT_HOST_CHILD_FAIL_RELAY, true,
                             "the relay to the server did not start");
        }
        childSendCpu();
        childCpuSentMs = (uint32_t)SDL_GetTicks();
    }
    childOfficialWanted = p->officialOnly;
    childTableWanted = p->shippedTable;
    childMax = max;
    /* Until its first line: it runs, with no slots yet. */
    childStatus.running = true;
    botHostChildFormatFirstLines(ticket, ticketLen, max, line, sizeof(line),
                                 maxLine, sizeof(maxLine));
    childWrite(line);
    childWrite(maxLine);
    if (childReserve > 0) {
        char reserveLine[32];
        SDL_snprintf(reserveLine, sizeof(reserveLine), "reserve %d",
                     childReserve);
        childWrite(reserveLine);
    }
    childFrameSent = false;
    if (childFrameUs > 0) {
        char frameLine[32];
        SDL_snprintf(frameLine, sizeof(frameLine), "frame %d", childFrameUs);
        childWrite(frameLine);
        childFrameSent = true;
        childFrameSentUs = childFrameUs;
        childFrameSentMs = (uint32_t)SDL_GetTicks();
    }
#ifdef _WIN32
    const char *cpuNote = "";
#else
    const char *cpuNote = " (not applied here: nice +10 only)";
#endif
    CHILD_EVENT("[bothost] Bot Host child started (pid %lu): memory limit "
                "%d MiB, CPU cap %d%%%s, file sandbox %s, log %s",
                botHostChildPid(childProc), lim != NULL ? lim->memMb : 0,
                lim != NULL ? lim->cpuPct : 0, cpuNote,
                sandbox ? "on" : "off", log);
    return BOT_HOST_CHILD_STARTED;
}

static void childTakeLine(const char *line) {
    BotHostChildStatus st;
    int proto;
    bool official, fullMap, table;
    if (strncmp(line, "saltask ", 8) == 0) {
        /* A server asked the child a same-computer salt. This program
         * holds the machine id and the salt file: it gives the answer.
         * At most BOT_HOST_CHILD_MAX_SALT_LINES answers for one child. */
        char reply[BOT_HOST_CHILD_LINE_MAX];
        bool allowed = childSandboxed &&
                       childSaltLines < BOT_HOST_CHILD_MAX_SALT_LINES;
        if (botHostChildSaltReply(line, allowed, reply, sizeof(reply))) {
            if (allowed) childSaltLines++;
            childWrite(reply);
        }
        return;
    }
    if (botHostChildParseHello(line, &proto, &official, &fullMap, &table)) {
        childHello = true;
        childStatusMs = (uint32_t)SDL_GetTicks();
        if (!botHostChildHelloMatches(proto, official, fullMap, table,
                                      childOfficialWanted,
                                      childTableWanted)) {
            CHILD_EVENT("[bothost] the Bot Host child does not match this "
                        "program (protocol %d, official-only %d, full map "
                        "%d, brain table %d): it stops", proto,
                        (int)official, (int)fullMap, (int)table);
            childEnd = BOT_HOST_CHILD_ENDED_MISMATCH;
            botHostChildKill(childProc);
        }
        return;
    }
    if (botHostChildParseStatus(line, &st)) {
        childStatus = st;
        childStatusMs = (uint32_t)SDL_GetTicks();
        if (!st.running && st.refused) {
            childEnd = BOT_HOST_CHILD_ENDED_REFUSED;
        }
    }
}

/* The child's lines written since the last read (at most 16 reads). */
static void childReadLines(void) {
    char buf[1024];
    int n, guard = 0;
    while (guard++ < 16 &&
           (n = botHostChildRead(childProc, buf, sizeof(buf))) > 0) {
        int i;
        for (i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\n') {
                childLine[childLineLen] = '\0';
                if (childLineLen > 0 && childLine[childLineLen - 1] == '\r') {
                    childLine[childLineLen - 1] = '\0';
                }
                childTakeLine(childLine);
                childLineLen = 0;
            } else if (childLineLen + 1 < sizeof(childLine)) {
                childLine[childLineLen++] = c;
            }
        }
    }
}

void botHostChildClientPoll(void) {
    childReapPoll();
    if (childProc == NULL || childEnded) return;
    if (childSandboxed &&
        (uint32_t)SDL_GetTicks() - childCpuSentMs >= CHILD_CPU_EVERY_MS) {
        childCpuSentMs = (uint32_t)SDL_GetTicks();
        childSendCpu();
    }
    childReadLines();
#ifndef _WIN32
    /* Windows' job applies the memory limit itself; bothost_child_win.c
     * has no botHostChildOverMemory. On macOS RLIMIT_AS does not hold, so
     * the game looks at the child's memory once a second and ends a child
     * over its limit. It counts as a crash, as a brain the limits stopped
     * does elsewhere (the restart rule applies). */
    if (childEnd == BOT_HOST_CHILD_RUNS &&
        (uint32_t)SDL_GetTicks() - childMemCheckMs >= CHILD_MEM_EVERY_MS) {
        childMemCheckMs = (uint32_t)SDL_GetTicks();
        if (botHostChildOverMemory(childProc)) {
            CHILD_EVENT("[bothost] the Bot Host child uses more memory than "
                        "its limit: it is ended");
            childEnd = BOT_HOST_CHILD_ENDED_CRASH;
            (void)botHostChildKill(childProc);
        }
    }
#endif
    if (childStarting && childEnd == BOT_HOST_CHILD_RUNS) {
        unsigned char step = 0;
        int started = botHostChildStartStatus(childProc, &step);
        if (started > 0) {
            childStarting = false;
        } else if (started < 0 ||
                   (uint32_t)SDL_GetTicks() - childStartMs >=
                       BOT_HOST_CHILD_START_WAIT_MS) {
            /* As a failed start: in the sandbox that means no bots from
             * this computer in this game. */
            if (started == 0) {
                CHILD_EVENT("[bothost] the Bot Host child did not start its "
                            "program in %u ms: it is ended",
                            (unsigned)BOT_HOST_CHILD_START_WAIT_MS);
            } else if (step != 0 && step < 10) {
                CHILD_EVENT("[bothost] the Bot Host child could not enter "
                            "its sandbox (step %u): it is ended",
                            (unsigned)step);
            } else {
                CHILD_EVENT("[bothost] the Bot Host child did not start "
                            "(step %u): it is ended", (unsigned)step);
            }
            childStarting = false;
            childEnd = BOT_HOST_CHILD_ENDED_SANDBOX;
            botHostChildKill(childProc);
        }
    }
    if (!childHello && childEnd == BOT_HOST_CHILD_RUNS &&
        (uint32_t)SDL_GetTicks() - childStartMs >=
            BOT_HOST_CHILD_HELLO_WAIT_MS) {
        /* No hello in time: it is ended, and counts as a start failure
         * (in the sandbox: no bots for this game). */
        CHILD_EVENT("[bothost] the Bot Host child said no hello in %u ms: "
                    "it is ended", (unsigned)BOT_HOST_CHILD_HELLO_WAIT_MS);
        childEnd = childSandboxed ? BOT_HOST_CHILD_ENDED_SANDBOX
                                  : BOT_HOST_CHILD_ENDED_EARLY;
        botHostChildKill(childProc);
    }
    if (childHello && childEnd == BOT_HOST_CHILD_RUNS &&
        botHostChildStatusLate(childStatusMs, (uint32_t)SDL_GetTicks())) {
        /* It runs but says nothing: a child that hangs. It is ended and
         * counts as a crash, so the restart rule applies. Its lines are
         * read above first, so a game that did not poll for a while does
         * not end a child whose lines wait in the pipe. */
        CHILD_EVENT("[bothost] the Bot Host child sent no status line in %u "
                    "ms: it is ended",
                    (unsigned)BOT_HOST_CHILD_STATUS_WAIT_MS);
        childEnd = BOT_HOST_CHILD_ENDED_CRASH;
        (void)botHostChildKill(childProc);
    }
    if (!botHostChildAlive(childProc, &childExitCode)) {
        /* The lines it wrote just before its end (its hello, a last
         * status or salt) are still in the pipe: read once more. */
        childReadLines();
        childEnded = true;
        childStatus.running = false;
        childStatus.connected = false;
        childStatus.bots = 0;
        childStatus.consentAsking = false;
        if (childEnd == BOT_HOST_CHILD_RUNS) {
            if (childExitCode == BOT_HOST_CHILD_EXIT_REFUSED) {
                childEnd = BOT_HOST_CHILD_ENDED_REFUSED;
            } else if (childExitCode == BOT_HOST_CHILD_EXIT_STALLED) {
                /* Its bot loop stopped: a crash, so the restart rule
                 * applies. */
                childEnd = BOT_HOST_CHILD_ENDED_CRASH;
            } else if (childSandboxed &&
                       (childExitCode == BOT_HOST_CHILD_EXIT_SANDBOX ||
                        !childHello)) {
                /* No in-process host in its place: that would have no
                 * OS sandbox. */
                childEnd = BOT_HOST_CHILD_ENDED_SANDBOX;
            } else if (!childHello) {
                childEnd = BOT_HOST_CHILD_ENDED_EARLY;
            } else {
                childEnd = BOT_HOST_CHILD_ENDED_CRASH;
            }
        }
        if (childEnd == BOT_HOST_CHILD_ENDED_REFUSED) {
            childStatus.refused = true;
        }
        CHILD_EVENT("[bothost] Bot Host child ended (exit code %d, %s)",
                    childExitCode,
                    childEnd == BOT_HOST_CHILD_ENDED_REFUSED ? "the server "
                                                               "refused it"
                    : childEnd == BOT_HOST_CHILD_ENDED_EARLY ? "before it "
                                                               "said hello"
                    : childEnd == BOT_HOST_CHILD_ENDED_MISMATCH
                        ? "it did not match"
                    : childEnd == BOT_HOST_CHILD_ENDED_SANDBOX
                        ? "in its sandbox, before it said hello: no bots "
                          "from this computer in this game"
                        : "by itself");
    }
}

void botHostChildClientStop(bool tellServer) {
    int code = 0;
    if (childProc == NULL) return;
    if (!childEnded) {
        if (tellServer) {
            childWrite("quit");
            botHostChildCloseStdin(childProc);
            if (!botHostChildAlive(childProc, &code)) {
                CHILD_EVENT("[bothost] Bot Host child stopped (exit code %d)",
                            code);
            } else if (childKeep(childProc, childRelay, true,
                                 (uint32_t)SDL_GetTicks() +
                                     CHILD_STOP_WAIT_MS)) {
                /* No wait here: the poll frees it once it ended, and
                 * kills it if it still runs CHILD_STOP_WAIT_MS from now. */
                CHILD_EVENT("[bothost] Bot Host child (pid %lu) told to "
                            "stop: it is ended if it still runs in %u ms",
                            botHostChildPid(childProc),
                            (unsigned)CHILD_STOP_WAIT_MS);
                childRelay = NULL;
                childProc = NULL;
                childReset();
                return;
            } else {
                CHILD_EVENT("[bothost] Bot Host child cannot be kept to "
                            "stop by itself: it is ended");
                (void)botHostChildKill(childProc);
            }
        } else {
            (void)botHostChildKill(childProc);
            CHILD_EVENT("[bothost] Bot Host child ended without a word");
        }
    }
    childRelease(childProc, childRelay);
    childRelay = NULL;
    childProc = NULL;
    childReset();
}

void botHostChildClientKillKept(void) {
    uint32_t now = (uint32_t)SDL_GetTicks();
    ChildLost *n;
    int i;
    for (i = 0; i < CHILD_REAP_MAX; i++) {
        if (childReaps[i].proc != NULL && childReaps[i].killDue) {
            childReaps[i].killAtMs = now;
        }
    }
    for (n = childLost; n != NULL; n = n->next) {
        if (n->killDue) n->killAtMs = now;
    }
    childReapPoll();
}

bool botHostChildClientReaping(void) {
    int i;
    for (i = 0; i < CHILD_REAP_MAX; i++) {
        if (childReaps[i].proc != NULL) return true;
    }
    return childLost != NULL;
}

void botHostChildClientLoseForTest(BotHostChildProc *p) {
    if (p != NULL) (void)childLoseAdd(p, NULL, false, 0);
}

void botHostChildClientAdoptForTest(BotHostChildProc *p,
                                    uint32_t statusMs) {
    childReset();
    childProc = p;
    childRelay = NULL;
    childHello = true;
    childStatus.running = true;
    childStatusMs = statusMs;
    childStartMs = statusMs;
}

bool botHostChildClientReapForTest(BotHostChildProc *p) {
    int i;
    if (p == NULL) return false;
    for (i = 0; i < CHILD_REAP_MAX; i++) {
        if (childReaps[i].proc == NULL) {
            childReaps[i].proc = p;
            childReaps[i].relay = NULL;
            childReaps[i].killDue = false;
            childReaps[i].killAtMs = 0;
            return true;
        }
    }
    return false;
}

bool botHostChildClientActive(void) {
    return childProc != NULL;
}

void botHostChildClientStatus(BotHostChildStatus *out) {
    if (out == NULL) return;
    *out = childStatus;
    if (childProc == NULL || childEnded) out->running = false;
}

void botHostChildClientSetMax(int max) {
    char line[32];
    if (childProc == NULL || childEnded || max == childMax) return;
    childMax = max;
    SDL_snprintf(line, sizeof(line), "max %d", max);
    childWrite(line);
}

void botHostChildClientSetReserve(int pct) {
    char line[32];
    if (pct == childReserve) return;
    childReserve = pct;
    if (childProc == NULL || childEnded) return;
    SDL_snprintf(line, sizeof(line), "reserve %d", pct);
    childWrite(line);
}

void botHostChildClientSetFrameUs(int us) {
    char line[32];
    uint32_t now;
    if (us < 0) us = 0;
    if (us > BOT_HOST_CHILD_FRAME_US_MAX) us = BOT_HOST_CHILD_FRAME_US_MAX;
    childFrameUs = us;
    if (childProc == NULL || childEnded) return;
    now = (uint32_t)SDL_GetTicks();
    if (!botHostChildFrameSendDue(childFrameSent, childFrameSentUs,
                                  childFrameSentMs, us, now)) {
        return;
    }
    SDL_snprintf(line, sizeof(line), "frame %d", us);
    childWrite(line);
    childFrameSent = true;
    childFrameSentUs = us;
    childFrameSentMs = now;
}

bool botHostChildClientSetBrain(const char *name) {
    char line[96];   /* "brain " and a name of BOT_HOST_BRAIN_NAME_LEN */
    if (!botHostChildFormatBrainLine(name, line, sizeof(line))) return false;
    if (childProc == NULL || childEnded) return true;
    childWrite(line);
    return true;
}

void botHostChildClientConsent(bool yes) {
    if (childProc == NULL || childEnded) return;
    childWrite(yes ? "consent 1" : "consent 0");
    /* The question is answered: no prompt until the child asks again. */
    childStatus.consentAsking = false;
}

const char *botHostChildClientFailWhy(void) {
    return childFailWhy;
}

BotHostChildEnd botHostChildClientEnd(void) {
    if (childProc == NULL || !childEnded) return BOT_HOST_CHILD_RUNS;
    return childEnd;
}

bool botHostChildClientHello(void) {
    return childProc != NULL && childHello;
}

bool botHostChildClientSandboxed(void) {
    return childLastSandboxed;
}
