/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 *Name:          Bot Worker Pool
 *Filename:      bot_worker_pool.c
 *Author:        John Morrison
 *Purpose:
 *  Fixed-size SDL3-backed worker thread pool for parallel
 *  per-bot jobs. Process-wide singleton, single producer
 *  (the main thread). botManagerTick runs each tick's bot
 *  brain thinks on it.
 *
 *  Queueing model - one shared job list per run:
 *    The producer writes the run (job list, count, job
 *    function, user data) and resets a shared atomic job
 *    index, then signals the go semaphore of each worker it
 *    needs. Every runner (the woken workers and the producer
 *    itself) takes the next job with an atomic fetch-add on
 *    that index and runs it, until the index passes the
 *    count. Then each woken worker signals its own done
 *    semaphore once, and the producer waits on exactly those
 *    done semaphores.
 *
 *    So a free runner always takes the next job. The old
 *    per-worker slots handed job i to worker i % N, and on
 *    wrap job i waited for that one worker even when others
 *    were idle.
 *
 *    The jobs run in the order of the list the caller gives;
 *    botManagerTick puts the longest last think first.
 *
 *    The run fields are written before the go signals and
 *    read after the go waits; each job's writes are made
 *    before its runner's done signal and read after the
 *    producer's done wait. Each semaphore pair is a
 *    release/acquire. No worker reads the run after it
 *    signals done, so the next run can write it again.
 *********************************************************/

#include "bot_worker_pool.h"

#include <SDL3/SDL.h>

#include "../common/wb_log.h"

#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)

/* A web build without -pthread has no threads; the pool degrades to a
 * no-op shell that runs every job inline on the calling thread. The four
 * entry points keep the same signatures so callers compile unchanged. */

bool botWorkerPoolCreate(int workerCount) {
    (void)workerCount;
    return true;
}

void botWorkerPoolDestroy(void) {
}

void botWorkerPoolRun(const int *botIndices, int count,
                      BotJobFn jobFn, void *userData) {
    for (int i = 0; i < count; i++) {
        jobFn(botIndices[i], userData);
    }
}

int botWorkerPoolGetSize(void) {
    return 0;
}

#else /* !__EMSCRIPTEN__ || __EMSCRIPTEN_PTHREADS__ */

typedef struct BotWorker {
    SDL_Thread    *thread;
    SDL_Semaphore *go;
    SDL_Semaphore *done;
    int            id;
} BotWorker;

static struct {
    BotWorker    *workers;
    int           workerCount;
    SDL_AtomicInt quit;
    /* One producer at a time. A client that runs a Bot Host inside the
     * program has two: the host's thread and the program's own bots. The
     * second waits for the first batch to finish. */
    SDL_Mutex    *runLock;
} g_pool;

/* The current run. Producer writes every field (and sets next to 0) before
 * it signals any go; runners read them after their go wait. */
static struct {
    const int    *botIndices;
    int           count;
    BotJobFn      jobFn;
    void         *userData;
    SDL_AtomicInt next;   /* the next job to take (fetch-add) */
} g_run;

/* Take and run jobs from the current run until none is left. Called by
 * each woken worker and by the producer. */
static void runTakeJobs(void) {
    for (;;) {
        int k = SDL_AddAtomicInt(&g_run.next, 1);
        if (k >= g_run.count) {
            return;
        }
        g_run.jobFn(g_run.botIndices[k], g_run.userData);
    }
}

static int workerThreadFn(void *data) {
    BotWorker *w = (BotWorker *)data;
    /* The OS-level thread name is set by the `name` argument we pass
     * to SDL_CreateThread below; SDL_SetCurrentThreadName would be
     * redundant and isn't available on older SDL3 builds. */

    for (;;) {
        SDL_WaitSemaphore(w->go);
        if (SDL_GetAtomicInt(&g_pool.quit)) {
            return 0;
        }
        runTakeJobs();
        SDL_SignalSemaphore(w->done);
    }
}

/* Tear down whatever exists. `threadsCreated` is the number of entries
 * in g_pool.workers[] whose `thread` field has a live SDL_Thread that
 * needs to be signalled to quit and joined. Semaphores are destroyed
 * for every slot whose go/done pointers are non-NULL, regardless of
 * whether the corresponding thread was ever created. Safe to call from
 * the failure path of botWorkerPoolCreate (where some semaphores or
 * threads may never have been created) and from botWorkerPoolDestroy
 * (where everything was created). */
static void poolTeardown(int threadsCreated) {
    if (g_pool.workers == NULL) {
        return;
    }
    SDL_SetAtomicInt(&g_pool.quit, 1);
    for (int i = 0; i < threadsCreated; i++) {
        if (g_pool.workers[i].go != NULL) {
            SDL_SignalSemaphore(g_pool.workers[i].go);
        }
    }
    for (int i = 0; i < threadsCreated; i++) {
        if (g_pool.workers[i].thread != NULL) {
            SDL_WaitThread(g_pool.workers[i].thread, NULL);
        }
    }
    for (int i = 0; i < g_pool.workerCount; i++) {
        if (g_pool.workers[i].go != NULL) {
            SDL_DestroySemaphore(g_pool.workers[i].go);
        }
        if (g_pool.workers[i].done != NULL) {
            SDL_DestroySemaphore(g_pool.workers[i].done);
        }
    }
    SDL_free(g_pool.workers);
    g_pool.workers = NULL;
    g_pool.workerCount = 0;
    if (g_pool.runLock != NULL) {
        SDL_DestroyMutex(g_pool.runLock);
        g_pool.runLock = NULL;
    }
    SDL_SetAtomicInt(&g_pool.quit, 0);
}

bool botWorkerPoolCreate(int workerCount) {
    if (g_pool.workers != NULL) {
        WB_LOG_WARN(WB_LOG_CAT_PLATFORM,
                    "bot worker pool already created (size %d); ignoring",
                    g_pool.workerCount);
        return true;
    }
    if (workerCount <= 0) {
        return true;
    }
    if (workerCount > MAX_TANKS - 1) {
        workerCount = MAX_TANKS - 1;
    }

    g_pool.workers = (BotWorker *)SDL_calloc((size_t)workerCount,
                                             sizeof(BotWorker));
    if (g_pool.workers == NULL) {
        WB_LOG_ERROR(WB_LOG_CAT_PLATFORM,
                     "bot worker pool: workers alloc failed for %d workers",
                     workerCount);
        return false;
    }
    g_pool.workerCount = workerCount;
    SDL_SetAtomicInt(&g_pool.quit, 0);
    g_pool.runLock = SDL_CreateMutex();
    if (g_pool.runLock == NULL) {
        WB_LOG_ERROR(WB_LOG_CAT_PLATFORM,
                     "bot worker pool: run lock create failed");
        poolTeardown(0);
        return false;
    }

    /* Allocate every semaphore first; on failure poolTeardown can wipe
     * them in one pass without needing to know which were created. */
    for (int i = 0; i < workerCount; i++) {
        g_pool.workers[i].id   = i;
        g_pool.workers[i].go   = SDL_CreateSemaphore(0);
        g_pool.workers[i].done = SDL_CreateSemaphore(0);
        if (g_pool.workers[i].go == NULL ||
            g_pool.workers[i].done == NULL) {
            WB_LOG_ERROR(WB_LOG_CAT_PLATFORM,
                         "bot worker pool: semaphore create failed at "
                         "worker %d", i);
            poolTeardown(0);
            return false;
        }
    }

    /* Threads come last so any partial failure can join only what was
     * actually created. */
    for (int i = 0; i < workerCount; i++) {
        char name[32];
        SDL_snprintf(name, sizeof(name), "botpool-%d", i);
        g_pool.workers[i].thread =
            SDL_CreateThread(workerThreadFn, name, &g_pool.workers[i]);
        if (g_pool.workers[i].thread == NULL) {
            WB_LOG_ERROR(WB_LOG_CAT_PLATFORM,
                         "bot worker pool: thread create failed at "
                         "worker %d (created %d of %d)",
                         i, i, workerCount);
            poolTeardown(i);
            return false;
        }
    }

    WB_LOG_INFO(WB_LOG_CAT_PLATFORM,
                "bot worker pool: %d workers ready", workerCount);
    return true;
}

void botWorkerPoolDestroy(void) {
    if (g_pool.workers == NULL) {
        return;
    }
    poolTeardown(g_pool.workerCount);
}

void botWorkerPoolRun(const int *botIndices, int count,
                      BotJobFn jobFn, void *userData) {
    if (g_pool.workerCount == 0 || count <= 1) {
        for (int i = 0; i < count; i++) {
            jobFn(botIndices[i], userData);
        }
        return;
    }

    SDL_LockMutex(g_pool.runLock);
    /* Wake only as many workers as there are jobs past the producer's
     * own first one; a woken worker that finds no job left just signals
     * done. */
    const int woken = (count - 1 < g_pool.workerCount) ? count - 1
                                                       : g_pool.workerCount;
    g_run.botIndices = botIndices;
    g_run.count      = count;
    g_run.jobFn      = jobFn;
    g_run.userData   = userData;
    SDL_SetAtomicInt(&g_run.next, 0);
    for (int i = 0; i < woken; i++) {
        SDL_SignalSemaphore(g_pool.workers[i].go);
    }

    /* The producer takes jobs too, so it is never idle on the wait. */
    runTakeJobs();

    /* Each woken worker signals its done exactly once per run, after its
     * last job; once all are in, no worker touches g_run. */
    for (int i = 0; i < woken; i++) {
        SDL_WaitSemaphore(g_pool.workers[i].done);
    }
    SDL_UnlockMutex(g_pool.runLock);
}

int botWorkerPoolGetSize(void) {
    return g_pool.workerCount;
}

#endif /* __EMSCRIPTEN__ && !__EMSCRIPTEN_PTHREADS__ */
