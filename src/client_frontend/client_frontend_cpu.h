/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CLIENT_FRONTEND_CPU_H
#define CLIENT_FRONTEND_CPU_H

/*
 * The CPU Usage rows of the System Info panel.
 *
 * The main loop of each client (desktop, Android, iOS, web) marks the work
 * it does as slices — drawing the game view, stepping the client
 * simulation, running the player's own brain, and on the web the local
 * server's tick — with clientFrontCpuBegin / clientFrontCpuEnd. A slice
 * opened inside another is taken out of the outer one, so no time is
 * counted twice. The client's transport keeps its own running total
 * (clientSimNetGetBusyNs); its time is taken out of whatever slice it ran
 * in and shown on its own row. A slice opened while a transport call is
 * running (a panel drawn as a packet is applied) keeps its time on its own
 * row, and the Network row leaves it out. A hosted server ticking on its
 * own thread keeps a running total too (serverLifecycleGetBusyNs).
 *
 * Once a second clientFrontCpuSample turns what was gathered into
 * percentages of the real time that passed since the last sample, so the
 * rows stay right whatever the frame rate, and keep updating while the
 * game is paused.
 */

#include <stdbool.h>
#include <stdint.h>

#include "client_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  CLIENT_FRONT_CPU_GRAPHICS = 0, /* drawing the game view and its panels */
  CLIENT_FRONT_CPU_SIM,          /* the client's own simulation steps */
  CLIENT_FRONT_CPU_NET,          /* the client's network transport */
  CLIENT_FRONT_CPU_AI,           /* the player's own brain */
  CLIENT_FRONT_CPU_SERVER,       /* the hosted server's tick */
  CLIENT_FRONT_CPU_ROWS
} ClientFrontCpuRow;

/* How long each sample covers, in nanoseconds. */
#define CLIENT_FRONT_CPU_WINDOW_NS 1000000000ull

/* The figures of the last finished sample. pct[] holds every row;
 * mainThreadPct is the sum of the rows timed on the main thread
 * (Graphics, Sim, Net and AI). The hosted server's row is not part of it:
 * on the desktop and Android it ticks on a thread of its own, and on the
 * web, where the main thread runs it, it is still shown apart so that the
 * total means the same everywhere. */
typedef struct {
  float pct[CLIENT_FRONT_CPU_ROWS];
  float mainThreadPct;
  bool  valid;   /* false until the first sample has finished */
} ClientFrontCpuFigures;

/* The arithmetic, kept apart from the clock so it can be tested.
 * Returns sliceNs as a percentage of windowNs. A window of 0 gives 0. A
 * slice can come out a little longer than its window, because a slice is
 * counted when it ends, so time it spent before the window began lands in
 * this one; the result is clamped to 100. */
float clientFrontCpuPercent(uint64_t sliceNs, uint64_t windowNs);

/* Fill out->pct[] from per-row nanoseconds over a window of windowNs, and
 * out->mainThreadPct from the main-thread rows, itself clamped to 100.
 * Sets out->valid. */
void clientFrontCpuFiguresFrom(const uint64_t sliceNs[CLIENT_FRONT_CPU_ROWS],
                               uint64_t windowNs, ClientFrontCpuFigures *out);

/* Exclusive time of a slice: its whole length, less the slices opened
 * inside it and less the transport time it saw that those inner slices did
 * not already take out. Never below 0. */
uint64_t clientFrontCpuExclusiveNs(uint64_t lengthNs, uint64_t innerNs,
                                   uint64_t netNs, uint64_t innerNetNs);

/* Start afresh: drop what was gathered, forget the last figures and start
 * the next window now. cs is the ClientSim whose transport time is read
 * (NULL between games: no transport time is read then). serverBusyNs is
 * the hosted server's running total as clientFrontCpuSample takes it. The
 * calling thread becomes the one slices are counted on; calls from any
 * other thread are ignored, as some front-end draws are also reached from
 * the hosted server's thread. Call it as each game view opens, and with
 * NULL once the game view is left, before the ClientSim can go. */
void clientFrontCpuReset(const ClientSim *cs, uint64_t serverBusyNs);

/* Open a slice for row on the main thread. Every Begin needs its End,
 * with slices closed in the reverse order they were opened. */
void clientFrontCpuBegin(ClientFrontCpuRow row);
void clientFrontCpuEnd(void);

/* Call once per pass of the main loop, with no slice open. When the window
 * has run its length, turns it into figures and starts the next one.
 * serverBusyNs is the hosted server's running total
 * (serverLifecycleGetBusyNs), or 0 where the server's tick is timed as a
 * slice instead. */
void clientFrontCpuSample(uint64_t serverBusyNs);

/* The last finished sample's figures. */
void clientFrontCpuGet(ClientFrontCpuFigures *out);

#ifdef __cplusplus
}
#endif

#endif /* CLIENT_FRONTEND_CPU_H */
