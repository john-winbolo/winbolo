/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "client_frontend_cpu.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "client_net.h"  /* clientSimNetGetBusyNs, clientSimNetIsBusy */

/* Deeper than any nesting the clients reach (a status-bar draw inside the
 * game view's draw inside a simulation step is three); a slice past the
 * limit is not counted rather than overrunning the stack. */
#define CPU_MAX_OPEN 8

typedef struct {
  ClientFrontCpuRow row;
  uint64_t startNs;
  uint64_t netStartNs;
  uint64_t overlapStartNs;  /* s_netOverlapNs when the slice opened */
  uint64_t innerNs;     /* full length of the slices opened inside this one */
  uint64_t innerNetNs;  /* transport time those inner slices saw */
  bool     inNet;       /* opened while a transport call was running */
} CpuOpenSlice;

static const ClientSim *s_cs = NULL;
/* The thread slices are counted on. clientFrontCpuReset writes it on the
 * main thread while the hosted server's thread may be reading it in a
 * Begin or End, and a 64-bit value is not read or written in one step
 * everywhere, so both go through the spin lock. */
static SDL_ThreadID     s_mainThread = 0;
static SDL_SpinLock     s_mainThreadLock = 0;
static CpuOpenSlice     s_open[CPU_MAX_OPEN];
static int              s_openCount = 0;
static int              s_overflow = 0;  /* Begins past CPU_MAX_OPEN */
static uint64_t         s_rowNs[CLIENT_FRONT_CPU_ROWS];
static uint64_t         s_windowStartNs = 0;
static uint64_t         s_windowNetStartNs = 0;
/* Running total of the slices opened while a transport call was running (a
 * panel drawn as a packet is applied). The transport's own total takes in
 * the whole of that call, the slice included, so this much is taken back
 * out of the transport time wherever it is used: the slice keeps its time
 * on its own row and the Network row does not count it again. */
static uint64_t         s_netOverlapNs = 0;
static uint64_t         s_windowOverlapStartNs = 0;
static uint64_t         s_windowServerStartNs = 0;
/* Time in present and frames shown, since the window started. */
static uint64_t         s_waitNs = 0;
static uint32_t         s_waitFrames = 0;
static uint64_t         s_waitStartNs = 0;
static bool             s_waitOpen = false;
static ClientFrontCpuFigures s_figures;

float clientFrontCpuPercent(uint64_t sliceNs, uint64_t windowNs) {
  double pct;
  if (windowNs == 0) return 0.0f;
  pct = (double)sliceNs * 100.0 / (double)windowNs;
  if (pct > 100.0) pct = 100.0;
  return (float)pct;
}

void clientFrontCpuFiguresFrom(const uint64_t sliceNs[CLIENT_FRONT_CPU_ROWS],
                               uint64_t windowNs, ClientFrontCpuFigures *out) {
  uint64_t mainNs = 0;
  int i;
  if (out == NULL) return;
  for (i = 0; i < CLIENT_FRONT_CPU_ROWS; i++) {
    out->pct[i] = clientFrontCpuPercent(sliceNs[i], windowNs);
  }
  mainNs = sliceNs[CLIENT_FRONT_CPU_GRAPHICS] + sliceNs[CLIENT_FRONT_CPU_SIM] +
           sliceNs[CLIENT_FRONT_CPU_NET] + sliceNs[CLIENT_FRONT_CPU_AI];
  out->mainThreadPct = clientFrontCpuPercent(mainNs, windowNs);
  out->valid = true;
}

bool clientFrontCpuWaitFrom(uint64_t waitNs, uint32_t frames,
                            uint64_t windowNs, float *msPerFrame,
                            float *pct) {
  float ms = 0.0f, share = 0.0f;
  bool have = frames > 0 && windowNs > 0;
  if (have) {
    ms = (float)((double)waitNs / 1.0e6 / (double)frames);
    share = clientFrontCpuPercent(waitNs, windowNs);
  }
  if (msPerFrame != NULL) *msPerFrame = ms;
  if (pct != NULL) *pct = share;
  return have;
}

uint64_t clientFrontCpuExclusiveNs(uint64_t lengthNs, uint64_t innerNs,
                                   uint64_t netNs, uint64_t innerNetNs) {
  /* The transport time this slice saw outside its inner slices. */
  uint64_t ownNet = (netNs > innerNetNs) ? netNs - innerNetNs : 0;
  uint64_t taken = innerNs + ownNet;
  return (lengthNs > taken) ? lengthNs - taken : 0;
}

static uint64_t cpuNetNs(void) {
  return clientSimNetGetBusyNs(s_cs);
}

/* The growth of a running total since start. A total that went back (the
 * ClientSim was set up again in place) counts as no growth. */
static uint64_t cpuGrowth(uint64_t now, uint64_t start) {
  return (now > start) ? now - start : 0;
}

/* Transport time between two reads: the growth of the transport's total,
 * less the slices that ran inside transport calls over the same span. */
static uint64_t cpuNetSpan(uint64_t netStartNs, uint64_t overlapStartNs) {
  uint64_t net = cpuGrowth(cpuNetNs(), netStartNs);
  uint64_t overlap = cpuGrowth(s_netOverlapNs, overlapStartNs);
  return (net > overlap) ? net - overlap : 0;
}

static bool cpuOnMainThread(void) {
  SDL_ThreadID mainThread;
  SDL_LockSpinlock(&s_mainThreadLock);
  mainThread = s_mainThread;
  SDL_UnlockSpinlock(&s_mainThreadLock);
  return mainThread != 0 && SDL_GetCurrentThreadID() == mainThread;
}

void clientFrontCpuReset(const ClientSim *cs, uint64_t serverBusyNs) {
  s_cs = cs;
  SDL_LockSpinlock(&s_mainThreadLock);
  s_mainThread = SDL_GetCurrentThreadID();
  SDL_UnlockSpinlock(&s_mainThreadLock);
  s_openCount = 0;
  s_overflow = 0;
  memset(s_rowNs, 0, sizeof(s_rowNs));
  memset(&s_figures, 0, sizeof(s_figures));
  s_windowStartNs = SDL_GetTicksNS();
  s_windowNetStartNs = cpuNetNs();
  s_netOverlapNs = 0;
  s_windowOverlapStartNs = 0;
  s_windowServerStartNs = serverBusyNs;
  s_waitNs = 0;
  s_waitFrames = 0;
  s_waitOpen = false;
}

void clientFrontCpuBegin(ClientFrontCpuRow row) {
  CpuOpenSlice *s;
  if (!cpuOnMainThread()) return;
  if (s_openCount >= CPU_MAX_OPEN) {
    s_overflow++;
    return;
  }
  s = &s_open[s_openCount++];
  s->row = row;
  s->netStartNs = cpuNetNs();
  s->overlapStartNs = s_netOverlapNs;
  s->innerNs = 0;
  s->innerNetNs = 0;
  s->inNet = clientSimNetIsBusy(s_cs);
  s->startNs = SDL_GetTicksNS();
}

void clientFrontCpuEnd(void) {
  CpuOpenSlice *s;
  uint64_t lengthNs, netNs;
  if (!cpuOnMainThread()) return;
  if (s_overflow > 0) {
    s_overflow--;
    return;
  }
  if (s_openCount == 0) return;
  s = &s_open[--s_openCount];
  lengthNs = SDL_GetTicksNS() - s->startNs;
  netNs = cpuNetSpan(s->netStartNs, s->overlapStartNs);
  s_rowNs[s->row] += clientFrontCpuExclusiveNs(lengthNs, s->innerNs,
                                               netNs, s->innerNetNs);
  if (s_openCount > 0) {
    CpuOpenSlice *outer = &s_open[s_openCount - 1];
    outer->innerNs += lengthNs;
    outer->innerNetNs += netNs;
    /* Only the outermost slice of a transport call adds to the overlap:
     * the slices inside it are already part of its length. */
    if (s->inNet && !outer->inNet) s_netOverlapNs += lengthNs;
  } else if (s->inNet) {
    s_netOverlapNs += lengthNs;
  }
}

void clientFrontCpuSample(uint64_t serverBusyNs) {
  uint64_t nowNs, netNs;
  if (!cpuOnMainThread()) return;
  nowNs = SDL_GetTicksNS();
  if (nowNs - s_windowStartNs < CLIENT_FRONT_CPU_WINDOW_NS) return;

  netNs = cpuNetNs();
  s_rowNs[CLIENT_FRONT_CPU_NET] +=
      cpuNetSpan(s_windowNetStartNs, s_windowOverlapStartNs);
  s_rowNs[CLIENT_FRONT_CPU_SERVER] +=
      cpuGrowth(serverBusyNs, s_windowServerStartNs);
  clientFrontCpuFiguresFrom(s_rowNs, nowNs - s_windowStartNs, &s_figures);
  s_figures.haveWait = clientFrontCpuWaitFrom(
      s_waitNs, s_waitFrames, nowNs - s_windowStartNs,
      &s_figures.waitMsPerFrame, &s_figures.waitPct);

  memset(s_rowNs, 0, sizeof(s_rowNs));
  s_waitNs = 0;
  s_waitFrames = 0;
  s_windowStartNs = nowNs;
  s_windowNetStartNs = netNs;
  s_windowOverlapStartNs = s_netOverlapNs;
  s_windowServerStartNs = serverBusyNs;
}

void clientFrontCpuWaitBegin(void) {
  if (!cpuOnMainThread()) return;
  s_waitStartNs = SDL_GetTicksNS();
  s_waitOpen = true;
}

void clientFrontCpuWaitEnd(bool frameShown) {
  uint64_t lengthNs;
  if (!cpuOnMainThread() || !s_waitOpen) return;
  s_waitOpen = false;
  lengthNs = SDL_GetTicksNS() - s_waitStartNs;
  s_waitNs += lengthNs;
  if (frameShown) s_waitFrames++;
  /* A wait inside a slice is not that slice's work: it is taken off as an
   * inner slice's length is, so it is counted once, as the wait. */
  if (s_openCount > 0) s_open[s_openCount - 1].innerNs += lengthNs;
}

void clientFrontCpuPresent(SDL_Renderer *renderer) {
  if (renderer == NULL) return;
  /* What the renderer has queued is turned into the graphics card's
   * commands here, as drawing, so the timed present below is as near to the
   * wait alone as SDL allows: what is left in it is the last copy to the
   * window and handing the frame over. */
  clientFrontCpuBegin(CLIENT_FRONT_CPU_GRAPHICS);
  SDL_FlushRenderer(renderer);
  clientFrontCpuEnd();
  clientFrontCpuWaitBegin();
  SDL_RenderPresent(renderer);
  clientFrontCpuWaitEnd(true);
}

void clientFrontCpuGet(ClientFrontCpuFigures *out) {
  if (out == NULL) return;
  *out = s_figures;
}
