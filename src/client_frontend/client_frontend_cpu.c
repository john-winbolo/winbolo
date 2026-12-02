/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "client_frontend_cpu.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "client_net.h"  /* clientSimNetGetBusyNs */

/* Deeper than any nesting the clients reach (a status-bar draw inside the
 * game view's draw inside a simulation step is three); a slice past the
 * limit is not counted rather than overrunning the stack. */
#define CPU_MAX_OPEN 8

typedef struct {
  ClientFrontCpuRow row;
  uint64_t startNs;
  uint64_t netStartNs;
  uint64_t innerNs;     /* full length of the slices opened inside this one */
  uint64_t innerNetNs;  /* transport time those inner slices saw */
} CpuOpenSlice;

static const ClientSim *s_cs = NULL;
static SDL_ThreadID     s_mainThread = 0;
static CpuOpenSlice     s_open[CPU_MAX_OPEN];
static int              s_openCount = 0;
static int              s_overflow = 0;  /* Begins past CPU_MAX_OPEN */
static uint64_t         s_rowNs[CLIENT_FRONT_CPU_ROWS];
static uint64_t         s_windowStartNs = 0;
static uint64_t         s_windowNetStartNs = 0;
static uint64_t         s_windowServerStartNs = 0;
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

static bool cpuOnMainThread(void) {
  return s_mainThread != 0 && SDL_GetCurrentThreadID() == s_mainThread;
}

void clientFrontCpuReset(const ClientSim *cs, uint64_t serverBusyNs) {
  s_cs = cs;
  s_mainThread = SDL_GetCurrentThreadID();
  s_openCount = 0;
  s_overflow = 0;
  memset(s_rowNs, 0, sizeof(s_rowNs));
  memset(&s_figures, 0, sizeof(s_figures));
  s_windowStartNs = SDL_GetTicksNS();
  s_windowNetStartNs = cpuNetNs();
  s_windowServerStartNs = serverBusyNs;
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
  s->innerNs = 0;
  s->innerNetNs = 0;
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
  netNs = cpuGrowth(cpuNetNs(), s->netStartNs);
  s_rowNs[s->row] += clientFrontCpuExclusiveNs(lengthNs, s->innerNs,
                                               netNs, s->innerNetNs);
  if (s_openCount > 0) {
    CpuOpenSlice *outer = &s_open[s_openCount - 1];
    outer->innerNs += lengthNs;
    outer->innerNetNs += netNs;
  }
}

void clientFrontCpuSample(uint64_t serverBusyNs) {
  uint64_t nowNs, netNs;
  if (!cpuOnMainThread()) return;
  nowNs = SDL_GetTicksNS();
  if (nowNs - s_windowStartNs < CLIENT_FRONT_CPU_WINDOW_NS) return;

  netNs = cpuNetNs();
  s_rowNs[CLIENT_FRONT_CPU_NET] += cpuGrowth(netNs, s_windowNetStartNs);
  s_rowNs[CLIENT_FRONT_CPU_SERVER] +=
      cpuGrowth(serverBusyNs, s_windowServerStartNs);
  clientFrontCpuFiguresFrom(s_rowNs, nowNs - s_windowStartNs, &s_figures);

  memset(s_rowNs, 0, sizeof(s_rowNs));
  s_windowStartNs = nowNs;
  s_windowNetStartNs = netNs;
  s_windowServerStartNs = serverBusyNs;
}

void clientFrontCpuGet(ClientFrontCpuFigures *out) {
  if (out == NULL) return;
  *out = s_figures;
}
