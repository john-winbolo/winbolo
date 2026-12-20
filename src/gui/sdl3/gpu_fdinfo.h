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
 *Name:          GPU fdinfo
 *Filename:      gpu_fdinfo.h
 *Purpose:
 *  Reads the statistics a Linux DRM driver writes in
 *  /proc/<pid>/fdinfo/<fd> for an open graphics card file
 *  (the kernel's "DRM client usage stats"), and turns two
 *  readings into a use figure. Text in, figures out: no
 *  files are read here, so it builds and is tested on every
 *  platform.
 *
 *  The keys read:
 *    drm-driver, drm-pdev, drm-client-id
 *    drm-engine-<engine>: <ns> ns      busy time
 *    drm-cycles-<engine>, drm-total-cycles-<engine>
 *                                      busy and all cycles
 *                                      (xe gives these)
 *    drm-total-<region>, drm-resident-<region>
 *    drm-memory-<region>               amdgpu's older key
 *  with a value in bytes, KiB, MiB or GiB.
 *  drm-engine-capacity- is not an engine. Several open files
 *  of one client give the same figures, so a client is
 *  counted once, by its card and client id.
 *********************************************************/

#ifndef GPU_FDINFO_H
#define GPU_FDINFO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GPU_FDINFO_ENGINES 16
#define GPU_FDINFO_REGIONS 12
#define GPU_FDINFO_NAME    32

typedef struct {
  char     name[GPU_FDINFO_NAME];
  bool     haveNs;
  uint64_t ns;            /* drm-engine-: busy time */
  bool     haveCycles;
  uint64_t cycles;        /* drm-cycles- */
  uint64_t totalCycles;   /* drm-total-cycles- */
} GpuFdinfoEngine;

typedef struct {
  char     name[GPU_FDINFO_NAME];
  bool     haveTotal;
  uint64_t total;         /* drm-total-, or drm-memory- */
  bool     haveResident;
  uint64_t resident;      /* drm-resident- */
} GpuFdinfoRegion;

/* One open file's figures, or, summed, one card's. */
typedef struct {
  char            driver[GPU_FDINFO_NAME];
  char            pdev[GPU_FDINFO_NAME];  /* "" when the driver gives none */
  bool            haveClientId;
  uint64_t        clientId;
  int             engineCount;
  GpuFdinfoEngine engine[GPU_FDINFO_ENGINES];
  int             regionCount;
  GpuFdinfoRegion region[GPU_FDINFO_REGIONS];
} GpuFdinfo;

/* Reads one fdinfo file's text into out. False when it is not a DRM
 * client's (no drm-driver line). */
bool gpuFdinfoParse(const char *text, size_t len, GpuFdinfo *out);

/* Adds the clients into cards, one GpuFdinfo a card (driver and pdev),
 * each client once (a client id seen before on the card is left out).
 * Returns the number of cards, at most maxCards. */
int gpuFdinfoSum(const GpuFdinfo *clients, int count, GpuFdinfo *cards,
                 int maxCards);

/* A card's memory: on the card itself (regions named vram... or local...)
 * and in system memory (gtt, cpu, system...). Resident figures where the
 * driver gives them, else totals. Each false when no region of its kind. */
bool gpuFdinfoLocalBytes(const GpuFdinfo *card, uint64_t *bytes);
bool gpuFdinfoSharedBytes(const GpuFdinfo *card, uint64_t *bytes);

/* Which card the game draws with, as a guess: the one holding the most
 * memory. -1 for none. */
int gpuFdinfoPickCard(const GpuFdinfo *cards, int count);

/* The engine counted as the 3D engine: gfx (amdgpu), render (i915, v3d),
 * rcs (xe), gpu (msm), else the first. -1 for none. */
int gpuFdinfoMainEngine(const GpuFdinfo *card);

/* The 3D engine's use between two readings of a card wallNs apart, as a
 * share held to 0..100: busy time over wall time, or busy cycles over all
 * cycles. False when there is no figure (no such engine in both, no time
 * passed, or the count went back, as when a client closed). */
bool gpuFdinfoUsage(const GpuFdinfo *before, const GpuFdinfo *after,
                    uint64_t wallNs, float *pct);

#ifdef __cplusplus
}
#endif

#endif /* GPU_FDINFO_H */
