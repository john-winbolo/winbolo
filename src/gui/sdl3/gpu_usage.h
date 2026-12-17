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
 *Name:          GPU Usage
 *Filename:      gpu_usage.h
 *Purpose:
 *  What the operating system says about this process on
 *  the graphics card, for the System Info window: how busy
 *  the card's 3D engine is with it, and the video memory it
 *  holds. SDL has no way to ask (no GPU timing, no use
 *  figure and no memory query), so each figure comes from
 *  the system itself:
 *
 *    Windows  the "GPU Engine" performance counters
 *             (Utilization Percentage of this process's 3D
 *             engines) and DXGI's QueryVideoMemoryInfo on
 *             the adapter SDL draws with
 *             (gpu_usage_win.c).
 *    Linux    the DRM driver's per-file statistics in
 *             /proc/self/fdinfo, and on AMD cards the whole
 *             card's figures in sysfs where those are
 *             missing (gpu_usage_linux.c).
 *
 *  Elsewhere (macOS, iOS, Android, the web) there are none,
 *  and a driver that publishes none gives none: every
 *  figure has a flag, and its row is shown only when set.
 *
 *  The figures are read on a thread of their own about once
 *  a second, and only while the window asks for them
 *  (gpuUsageWanted); it stops by itself a few seconds after
 *  the window is closed. Reading the last figures takes a
 *  lock and a copy.
 *********************************************************/

#ifndef GPU_USAGE_H
#define GPU_USAGE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GpuUsageFigures {
  /* How busy the 3D engine is with this process, as a share of the last
   * second. usageWholeCard: the figure is the whole card's, every
   * process's work together, as the only one there was. */
  bool     haveUsage;
  bool     usageWholeCard;
  float    usagePct;
  /* This process's memory on the card itself (dedicated video memory),
   * and the share of it the system will let the process have. */
  bool     haveLocal;
  uint64_t localBytes;
  bool     haveLocalBudget;
  uint64_t localBudget;
  /* This process's graphics memory in system memory (shared memory on
   * Windows, GTT or system on Linux), and its budget. */
  bool     haveShared;
  uint64_t sharedBytes;
  bool     haveSharedBudget;
  uint64_t sharedBudget;
  /* The whole card's video memory in use and in all, where the card
   * says (AMD on Linux). */
  bool     haveCardMem;
  uint64_t cardUsed;
  uint64_t cardTotal;
  /* The card the figures are for, as the system names it ("" for none),
   * and whether it is known to be the one the game draws with: false when
   * it was the system's choice because the game's could not be told. */
  char     card[128];
  bool     cardIsGames;
} GpuUsageFigures;

/* The System Info window's rows from these figures, in the order shown. */
typedef enum {
  GPU_USAGE_ROW_USAGE = 0,  /* 3D engine use, this game */
  GPU_USAGE_ROW_USAGE_CARD, /* the whole card busy */
  GPU_USAGE_ROW_LOCAL,      /* video memory, this game */
  GPU_USAGE_ROW_SHARED,     /* shared memory, this game */
  GPU_USAGE_ROW_CARD_MEM,   /* the whole card's video memory */
  GPU_USAGE_ROWS
} GpuUsageRow;

/* Which rows show: each only where its figure exists. Returns how many. */
int gpuUsageRows(const GpuUsageFigures *f, bool shown[GPU_USAGE_ROWS]);

/* Whether a Windows "GPU Engine" counter instance name, as
 *   pid_<pid>_luid_0x<high>_0x<low>_phys_<n>_eng_<n>_engtype_3D
 * is process pid's 3D engine: "pid_<pid>_" at the start (the underscore
 * keeping pid 12 from matching pid_123_), "engtype_3D" at the end, and,
 * when haveLuid, "luid_0x<high>_0x<low>_" with each half as 8 hex digits,
 * in either case. Plain text, so it is tested on every platform. */
bool gpuUsageEngineMatch(const char *name, unsigned long pid, bool haveLuid,
                         uint32_t luidHigh, uint32_t luidLow);

/* Asks for the figures to be read: call each frame the window is drawn.
 * The first call starts the reading thread; where there is nothing to read
 * (no source on this platform) it does nothing. deviceName is the name SDL
 * gives the GPU device the game draws with (SDL_PROP_GPU_DEVICE_NAME_STRING),
 * or NULL; on Windows it picks the adapter whose memory is read. */
void gpuUsageWanted(const char *deviceName);

/* The last figures read. False, with nothing set, before the first, and
 * once the reading thread has stopped. */
bool gpuUsageGet(GpuUsageFigures *out);

/* Stops the reading thread and waits for it: call before SDL_Quit, or when
 * the game's drawing ends. A later gpuUsageWanted starts it again. */
void gpuUsageShutdown(void);

/* What each platform's file gives: the state it keeps between reads, made
 * by gpuUsageSourceOpen as the reading thread starts and freed by
 * gpuUsageSourceClose as it ends. */
typedef struct GpuUsageSource GpuUsageSource;
GpuUsageSource *gpuUsageSourceOpen(const char *deviceName);
/* Reads the figures now into out (cleared first). */
void gpuUsageSourceRead(GpuUsageSource *src, GpuUsageFigures *out);
void gpuUsageSourceClose(GpuUsageSource *src);

#if defined(__linux__) && !defined(__ANDROID__)
/* The Linux source reading from other folders than /proc/self and
 * /sys/class/drm: for the tests, with sample folders laid out the same. */
GpuUsageSource *gpuUsageSourceOpenAt(const char *procSelf,
                                     const char *drmRoot);
#endif

#ifdef __cplusplus
}
#endif

#endif /* GPU_USAGE_H */
