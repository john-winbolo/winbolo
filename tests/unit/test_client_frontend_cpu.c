/*
 * The CPU Usage rows of the System Info panel
 * (src/client_frontend/client_frontend_cpu.c): a row as a share of the
 * real length of its window, the time a slice keeps once the slices and
 * the transport time inside it are taken out, and one whole window
 * gathered from slices, the transport's running total, the hosted
 * server's running total and slices from another thread.
 */

#include <math.h>
#include <stdint.h>

#include <SDL3/SDL.h>

#include "client_sim.h"
#include "client_sim_internal.h"   /* netBusyNs, the transport's total */
#include "client_frontend_cpu.h"
#include "test_harness.h"

#define CPU_MS(ms) ((uint64_t)(ms) * 1000000ull)

static bool cpuNear(float got, float want, float tol) {
    return fabsf(got - want) <= tol;
}

int run_client_frontend_cpu_percent(void) {
    /* The old panel divided 380 ms windows by 1000 ms. Over the window's
     * real length the same 95 ms is a quarter of it. */
    UT_ASSERT(cpuNear(clientFrontCpuPercent(CPU_MS(95), CPU_MS(380)), 25.0f, 0.001f));
    UT_ASSERT(cpuNear(clientFrontCpuPercent(CPU_MS(380), CPU_MS(1000)), 38.0f, 0.001f));
    /* Slices shorter than a millisecond still count. */
    UT_ASSERT(cpuNear(clientFrontCpuPercent(500000ull, CPU_MS(1000)), 0.05f, 0.0001f));
    UT_ASSERT(clientFrontCpuPercent(0, CPU_MS(1000)) == 0.0f);
    /* A window of no length has nothing to share out. */
    UT_ASSERT(clientFrontCpuPercent(CPU_MS(5), 0) == 0.0f);
    UT_ASSERT(clientFrontCpuPercent(0, 0) == 0.0f);
    /* A slice that began before its window can come out longer than it;
     * the row stops at 100. */
    UT_ASSERT(clientFrontCpuPercent(CPU_MS(1200), CPU_MS(1000)) == 100.0f);
    UT_ASSERT(clientFrontCpuPercent(CPU_MS(1000), CPU_MS(1000)) == 100.0f);
    return 0;
}

int run_client_frontend_cpu_figures(void) {
    uint64_t ns[CLIENT_FRONT_CPU_ROWS];
    ClientFrontCpuFigures f;

    /* A 1.25 s window, as a slow frame can make one. */
    ns[CLIENT_FRONT_CPU_GRAPHICS] = CPU_MS(500);
    ns[CLIENT_FRONT_CPU_SIM]      = CPU_MS(125);
    ns[CLIENT_FRONT_CPU_NET]      = CPU_MS(25);
    ns[CLIENT_FRONT_CPU_AI]       = 0;
    ns[CLIENT_FRONT_CPU_SERVER]   = CPU_MS(250);
    clientFrontCpuFiguresFrom(ns, CPU_MS(1250), &f);
    UT_ASSERT(f.valid);
    UT_ASSERT(cpuNear(f.pct[CLIENT_FRONT_CPU_GRAPHICS], 40.0f, 0.001f));
    UT_ASSERT(cpuNear(f.pct[CLIENT_FRONT_CPU_SIM], 10.0f, 0.001f));
    UT_ASSERT(cpuNear(f.pct[CLIENT_FRONT_CPU_NET], 2.0f, 0.001f));
    UT_ASSERT(f.pct[CLIENT_FRONT_CPU_AI] == 0.0f);
    UT_ASSERT(cpuNear(f.pct[CLIENT_FRONT_CPU_SERVER], 20.0f, 0.001f));
    /* The main-thread total leaves the hosted server out. */
    UT_ASSERT_MSG(cpuNear(f.mainThreadPct, 52.0f, 0.001f),
                  "main thread %.3f", (double)f.mainThreadPct);

    /* Main-thread rows that add past the window stop at 100. */
    ns[CLIENT_FRONT_CPU_GRAPHICS] = CPU_MS(700);
    ns[CLIENT_FRONT_CPU_SIM]      = CPU_MS(400);
    clientFrontCpuFiguresFrom(ns, CPU_MS(1000), &f);
    UT_ASSERT(f.mainThreadPct == 100.0f);

    /* A zero-length window gives zeros, not a division by zero. */
    clientFrontCpuFiguresFrom(ns, 0, &f);
    UT_ASSERT(f.valid && f.mainThreadPct == 0.0f &&
              f.pct[CLIENT_FRONT_CPU_GRAPHICS] == 0.0f);
    return 0;
}

/* The wait on the graphics card: time in present for each frame shown,
 * and its share of the window. */
int run_client_frontend_cpu_wait(void) {
    float ms = -1.0f, pct = -1.0f;
    /* 60 frames in a second, 5 ms each in present: 300 ms, 30 %. */
    UT_ASSERT(clientFrontCpuWaitFrom(CPU_MS(300), 60, CPU_MS(1000), &ms, &pct));
    UT_ASSERT(cpuNear(ms, 5.0f, 0.0001f));
    UT_ASSERT(cpuNear(pct, 30.0f, 0.001f));
    /* A window a little over a second long shares it out over its length. */
    UT_ASSERT(clientFrontCpuWaitFrom(CPU_MS(110), 10, CPU_MS(1100), &ms, &pct));
    UT_ASSERT(cpuNear(ms, 11.0f, 0.0001f));
    UT_ASSERT(cpuNear(pct, 10.0f, 0.001f));
    /* Under a millisecond a frame still shows. */
    UT_ASSERT(clientFrontCpuWaitFrom(144000ull * 2u, 2, CPU_MS(1000), &ms, &pct));
    UT_ASSERT(cpuNear(ms, 0.144f, 0.00001f));
    /* No frame shown: no figure, and both 0. */
    UT_ASSERT(!clientFrontCpuWaitFrom(CPU_MS(5), 0, CPU_MS(1000), &ms, &pct));
    UT_ASSERT(ms == 0.0f && pct == 0.0f);
    UT_ASSERT(!clientFrontCpuWaitFrom(CPU_MS(5), 3, 0, &ms, &pct));
    /* Vsync at 30 Hz held for longer than the window: the share stops at
     * 100, the time a frame does not. */
    UT_ASSERT(clientFrontCpuWaitFrom(CPU_MS(1200), 30, CPU_MS(1000), &ms, &pct));
    UT_ASSERT(cpuNear(ms, 40.0f, 0.0001f));
    UT_ASSERT(pct == 100.0f);
    /* Either out pointer may be NULL. */
    UT_ASSERT(clientFrontCpuWaitFrom(CPU_MS(10), 1, CPU_MS(1000), NULL, NULL));
    return 0;
}

int run_client_frontend_cpu_exclusive(void) {
    /* Nothing inside: the slice keeps its whole length. */
    UT_ASSERT(clientFrontCpuExclusiveNs(CPU_MS(10), 0, 0, 0) == CPU_MS(10));
    /* A 3 ms slice inside and 2 ms of transport time of its own. */
    UT_ASSERT(clientFrontCpuExclusiveNs(CPU_MS(10), CPU_MS(3), CPU_MS(2), 0) ==
              CPU_MS(5));
    /* Transport time that ran inside the inner slice is already in the
     * inner slice's length, so it is not taken out a second time. */
    UT_ASSERT(clientFrontCpuExclusiveNs(CPU_MS(10), CPU_MS(3), CPU_MS(3),
                                        CPU_MS(1)) == CPU_MS(5));
    /* More taken out than the slice lasted (clock steps between reads)
     * gives 0, never a wrapped huge value. */
    UT_ASSERT(clientFrontCpuExclusiveNs(CPU_MS(2), CPU_MS(3), 0, 0) == 0);
    UT_ASSERT(clientFrontCpuExclusiveNs(CPU_MS(2), 0, CPU_MS(5), 0) == 0);
    return 0;
}

/* Wait, without sleeping, until ms of wall-clock time have passed. */
static void cpuSpin(uint64_t ms) {
    uint64_t end = SDL_GetTicksNS() + CPU_MS(ms);
    while (SDL_GetTicksNS() < end) {
    }
}

static int SDLCALL cpuOtherThread(void *arg) {
    (void)arg;
    /* The hosted server's thread reaches some front-end draws: its slices
     * must not land in the main thread's rows. */
    clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
    cpuSpin(200);
    clientFrontCpuEnd();
    return 0;
}

/* pct of windowNs that ns is, the way the rows work it out. */
static float cpuShare(uint64_t ns, uint64_t windowNs) {
    return (float)((double)ns * 100.0 / (double)windowNs);
}

int run_client_frontend_cpu_window(void) {
    ClientSim *cs = clientSimAlloc();
    ClientFrontCpuFigures f;
    uint64_t start, t0, simNs, aiNs, gfxNs, inNetNs, windowNs;
    SDL_Thread *th;
    /* Percentage points. Every expected figure below is worked out from
     * what this test measured (the length of each slice and of the window
     * itself), so a loaded machine that stretches a spin or the wait for
     * the window moves both sides together; the tolerance only has to cover
     * the few clock reads between this test's and the rows' own. */
    const float tol = 1.0f;

    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);

    start = SDL_GetTicksNS();
    clientFrontCpuReset(cs, CPU_MS(1000));
    clientFrontCpuGet(&f);
    UT_ASSERT(!f.valid);

    /* 100 ms of simulation, 30 ms of it in the transport. */
    t0 = SDL_GetTicksNS();
    clientFrontCpuBegin(CLIENT_FRONT_CPU_SIM);
    cpuSpin(100);
    cs->netBusyNs += CPU_MS(30);
    clientFrontCpuEnd();
    simNs = SDL_GetTicksNS() - t0 - CPU_MS(30);

    /* A 50 ms brain run inside 100 ms of drawing. */
    t0 = SDL_GetTicksNS();
    clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
    cpuSpin(25);
    {
        uint64_t a0 = SDL_GetTicksNS();
        clientFrontCpuBegin(CLIENT_FRONT_CPU_AI);
        cpuSpin(50);
        clientFrontCpuEnd();
        aiNs = SDL_GetTicksNS() - a0;
    }
    cpuSpin(25);
    clientFrontCpuEnd();
    gfxNs = SDL_GetTicksNS() - t0 - aiNs;

    /* A 20 ms draw reached from inside a 60 ms transport call, itself
     * inside a simulation step: the draw is Graphics, the other 40 ms is
     * Network, and the step keeps nothing. The transport's total takes in
     * the whole call when it returns, the draw included. */
    clientFrontCpuBegin(CLIENT_FRONT_CPU_SIM);
    t0 = SDL_GetTicksNS();
    cs->netBusyDepth = 1;
    cpuSpin(20);
    {
        uint64_t g0 = SDL_GetTicksNS();
        clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
        cpuSpin(20);
        clientFrontCpuEnd();
        inNetNs = SDL_GetTicksNS() - g0;
    }
    cpuSpin(20);
    cs->netBusyDepth = 0;
    cs->netBusyNs += SDL_GetTicksNS() - t0;
    t0 = SDL_GetTicksNS() - t0;   /* the whole transport call */
    clientFrontCpuEnd();

    th = SDL_CreateThread(cpuOtherThread, "cpu-test", NULL);
    UT_ASSERT(th != NULL);
    SDL_WaitThread(th, NULL);

    /* Before the window has run its length nothing is published. */
    clientFrontCpuSample(CPU_MS(1000) + CPU_MS(250));
    clientFrontCpuGet(&f);
    UT_ASSERT(!f.valid);

    while (SDL_GetTicksNS() - start < CLIENT_FRONT_CPU_WINDOW_NS + CPU_MS(5)) {
        SDL_DelayNS(1000000);
    }
    /* The hosted server worked 250 ms of the window on its own thread. */
    clientFrontCpuSample(CPU_MS(1000) + CPU_MS(250));
    windowNs = SDL_GetTicksNS() - start;
    clientFrontCpuGet(&f);
    UT_ASSERT(f.valid);
    UT_ASSERT_MSG(cpuNear(f.pct[CLIENT_FRONT_CPU_SIM], cpuShare(simNs, windowNs), tol),
                  "sim %.2f want %.2f", (double)f.pct[CLIENT_FRONT_CPU_SIM],
                  (double)cpuShare(simNs, windowNs));
    UT_ASSERT_MSG(cpuNear(f.pct[CLIENT_FRONT_CPU_NET],
                          cpuShare(CPU_MS(30) + t0 - inNetNs, windowNs), tol),
                  "net %.2f want %.2f (a draw inside a transport call counted?)",
                  (double)f.pct[CLIENT_FRONT_CPU_NET],
                  (double)cpuShare(CPU_MS(30) + t0 - inNetNs, windowNs));
    UT_ASSERT_MSG(cpuNear(f.pct[CLIENT_FRONT_CPU_AI], cpuShare(aiNs, windowNs), tol),
                  "ai %.2f want %.2f", (double)f.pct[CLIENT_FRONT_CPU_AI],
                  (double)cpuShare(aiNs, windowNs));
    UT_ASSERT_MSG(cpuNear(f.pct[CLIENT_FRONT_CPU_GRAPHICS],
                          cpuShare(gfxNs + inNetNs, windowNs), tol),
                  "graphics %.2f want %.2f (another thread's slice counted?)",
                  (double)f.pct[CLIENT_FRONT_CPU_GRAPHICS],
                  (double)cpuShare(gfxNs + inNetNs, windowNs));
    UT_ASSERT_MSG(cpuNear(f.pct[CLIENT_FRONT_CPU_SERVER],
                          cpuShare(CPU_MS(250), windowNs), tol),
                  "server %.2f want %.2f", (double)f.pct[CLIENT_FRONT_CPU_SERVER],
                  (double)cpuShare(CPU_MS(250), windowNs));
    /* The four main-thread rows add up to the work done: nothing counted
     * twice and nothing lost. */
    UT_ASSERT_MSG(cpuNear(f.mainThreadPct,
                          cpuShare(simNs + CPU_MS(30) + aiNs + gfxNs + t0, windowNs),
                          2.0f * tol),
                  "main thread %.2f want %.2f", (double)f.mainThreadPct,
                  (double)cpuShare(simNs + CPU_MS(30) + aiNs + gfxNs + t0, windowNs));

    /* The next window starts empty: with nothing done in it, every row
     * reads 0 once it has run its length. */
    start = SDL_GetTicksNS();
    while (SDL_GetTicksNS() - start < CLIENT_FRONT_CPU_WINDOW_NS) {
        SDL_DelayNS(1000000);
    }
    clientFrontCpuSample(CPU_MS(1000) + CPU_MS(250));
    clientFrontCpuGet(&f);
    UT_ASSERT(f.valid && f.mainThreadPct == 0.0f &&
              f.pct[CLIENT_FRONT_CPU_SERVER] == 0.0f);

    clientFrontCpuReset(NULL, 0);
    clientSimDestroy(cs);
    return 0;
}

/* A wait timed inside a drawing slice (a pop-out's present) is the wait's,
 * not the slice's: Drawing keeps only the drawing round it, the wait holds
 * both presents, and the time a frame counts the game window's frame
 * alone. Nothing is counted twice. */
int run_client_frontend_cpu_wait_slice(void) {
    ClientFrontCpuFigures f;
    uint64_t start, t0, gfxNs, popNs, mainNs, windowNs;
    const float tol = 1.0f;

    start = SDL_GetTicksNS();
    clientFrontCpuReset(NULL, 0);

    t0 = SDL_GetTicksNS();
    clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
    cpuSpin(30);
    {
        uint64_t p0 = SDL_GetTicksNS();
        clientFrontCpuWaitBegin();
        cpuSpin(40);
        clientFrontCpuWaitEnd(false);
        popNs = SDL_GetTicksNS() - p0;
    }
    cpuSpin(30);
    clientFrontCpuEnd();
    gfxNs = SDL_GetTicksNS() - t0 - popNs;

    t0 = SDL_GetTicksNS();
    clientFrontCpuWaitBegin();
    cpuSpin(20);
    clientFrontCpuWaitEnd(true);
    mainNs = SDL_GetTicksNS() - t0;
    /* An end with no begin changes nothing. */
    clientFrontCpuWaitEnd(true);

    while (SDL_GetTicksNS() - start < CLIENT_FRONT_CPU_WINDOW_NS + CPU_MS(5)) {
        SDL_DelayNS(1000000);
    }
    clientFrontCpuSample(0);
    windowNs = SDL_GetTicksNS() - start;
    clientFrontCpuGet(&f);
    UT_ASSERT(f.valid && f.haveWait);
    UT_ASSERT_MSG(cpuNear(f.pct[CLIENT_FRONT_CPU_GRAPHICS], cpuShare(gfxNs, windowNs), tol),
                  "drawing %.2f want %.2f (the pop-out's present counted as drawing?)",
                  (double)f.pct[CLIENT_FRONT_CPU_GRAPHICS],
                  (double)cpuShare(gfxNs, windowNs));
    UT_ASSERT_MSG(cpuNear(f.waitPct, cpuShare(popNs + mainNs, windowNs), tol),
                  "wait %.2f want %.2f", (double)f.waitPct,
                  (double)cpuShare(popNs + mainNs, windowNs));
    /* One game frame shown: its time is both presents. */
    UT_ASSERT_MSG(cpuNear(f.waitMsPerFrame, (float)((double)(popNs + mainNs) / 1.0e6), 2.0f),
                  "ms a frame %.2f", (double)f.waitMsPerFrame);
    UT_ASSERT(cpuNear(f.mainThreadPct, cpuShare(gfxNs, windowNs), tol));
    return 0;
}
