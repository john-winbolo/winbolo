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
 *Name:          GPU Usage (Linux)
 *Filename:      gpu_usage_linux.c
 *Purpose:
 *  The figures of gpu_usage.h on Linux (not Android).
 *
 *  For this process: each open file under /dev/dri has its
 *  driver's statistics in /proc/self/fdinfo/<fd>
 *  (gpu_fdinfo.h), which give the 3D engine's busy time and
 *  the memory held in each region, per card. Use is the
 *  busy time gained over the wall time between two reads.
 *  The card is the one holding the most of this process's
 *  memory: the Vulkan loader opens every card's file.
 *
 *  For the whole card, AMD's driver gives in sysfs
 *  (/sys/class/drm/card<n>/device) gpu_busy_percent and
 *  mem_info_vram_used/_total, read for the card this
 *  process has open and no other: the busy figure is shown
 *  only when the driver gives no engine time for this
 *  process, and is labelled as the whole card's.
 *
 *  A driver that gives none of these gives no figures, and
 *  the rows stay hidden.
 *********************************************************/

#if defined(__linux__) && !defined(__ANDROID__)

#include "gpu_usage.h"
#include "gpu_fdinfo.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CLIENTS_MAX 32
#define CARDS_MAX   4

struct GpuUsageSource {
  GpuFdinfo clients[CLIENTS_MAX];
  GpuFdinfo cards[CARDS_MAX];
  GpuFdinfo last;          /* the card last read, for the use figure */
  bool      haveLast;
  uint64_t  lastNs;
  char      sysfs[520];    /* /sys/class/drm/card<n>/device of an AMD card,
                              or "" */
  bool      sysfsLooked;   /* looked for, for sysfsPdev */
  char      sysfsPdev[GPU_FDINFO_NAME];
  char      procSelf[200]; /* /proc/self, or a test's folder */
  char      drmRoot[200];  /* /sys/class/drm, or a test's folder */
};

static uint64_t nowNs(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* A small file's text, NUL-ended. Its length, or -1. */
static long readSmall(const char *path, char *buf, size_t size) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  long got = 0;
  if (fd < 0) return -1;
  while ((size_t)got + 1 < size) {
    ssize_t n = read(fd, buf + got, size - 1 - (size_t)got);
    if (n <= 0) break;
    got += n;
  }
  close(fd);
  buf[got] = '\0';
  return got;
}

static bool readSysfsNumber(const char *dir, const char *file,
                            uint64_t *out) {
  char path[600], text[32];
  snprintf(path, sizeof path, "%s/%s", dir, file);
  if (readSmall(path, text, sizeof text) <= 0) return false;
  char *end = NULL;
  unsigned long long n = strtoull(text, &end, 10);
  if (end == text) return false;
  *out = (uint64_t)n;
  return true;
}

/* The fdinfo of this process's open graphics card files: how many read. */
static int readClients(GpuUsageSource *src) {
  char fdDir[260];
  snprintf(fdDir, sizeof fdDir, "%s/fd", src->procSelf);
  DIR *dir = opendir(fdDir);
  struct dirent *ent;
  int count = 0;
  if (dir == NULL) return 0;
  while ((ent = readdir(dir)) != NULL && count < CLIENTS_MAX) {
    char path[520], target[64], text[8192];
    ssize_t n;
    if (ent->d_name[0] < '0' || ent->d_name[0] > '9') continue;
    snprintf(path, sizeof path, "%s/fd/%s", src->procSelf, ent->d_name);
    n = readlink(path, target, sizeof target - 1);
    if (n <= 0) continue;
    target[n] = '\0';
    if (strncmp(target, "/dev/dri/", 9) != 0) continue;
    snprintf(path, sizeof path, "%s/fdinfo/%s", src->procSelf, ent->d_name);
    long len = readSmall(path, text, sizeof text);
    if (len > 0 && gpuFdinfoParse(text, (size_t)len, &src->clients[count])) {
      count++;
    }
  }
  closedir(dir);
  return count;
}

/* The sysfs folder of the AMD card at pdev, the card this process has open,
 * or none. The device's address is compared first, so no other card's
 * files are read (reading one can wake a sleeping card); then the folder
 * counts only if it has gpu_busy_percent, which AMD's driver gives. */
static void findSysfs(GpuUsageSource *src, const char *pdev) {
  DIR *dir;
  struct dirent *ent;
  src->sysfs[0] = '\0';
  if (pdev == NULL || pdev[0] == '\0') return;
  dir = opendir(src->drmRoot);
  if (dir == NULL) return;
  while ((ent = readdir(dir)) != NULL) {
    char devPath[520], link[256];
    uint64_t unused;
    ssize_t n;
    if (strncmp(ent->d_name, "card", 4) != 0 || strchr(ent->d_name, '-')) {
      continue;
    }
    snprintf(devPath, sizeof devPath, "%s/%s/device", src->drmRoot,
             ent->d_name);
    n = readlink(devPath, link, sizeof link - 1);
    if (n <= 0) continue;
    link[n] = '\0';
    const char *base = strrchr(link, '/');
    base = base != NULL ? base + 1 : link;
    if (strcmp(base, pdev) != 0) continue;
    if (readSysfsNumber(devPath, "gpu_busy_percent", &unused)) {
      snprintf(src->sysfs, sizeof src->sysfs, "%s", devPath);
    }
    break;
  }
  closedir(dir);
}

GpuUsageSource *gpuUsageSourceOpenAt(const char *procSelf,
                                     const char *drmRoot) {
  GpuUsageSource *src = (GpuUsageSource *)calloc(1, sizeof(GpuUsageSource));
  if (src == NULL) return NULL;
  snprintf(src->procSelf, sizeof src->procSelf, "%s", procSelf);
  snprintf(src->drmRoot, sizeof src->drmRoot, "%s", drmRoot);
  return src;
}

GpuUsageSource *gpuUsageSourceOpen(const char *deviceName) {
  (void)deviceName; /* the card is told by the memory it holds */
  return gpuUsageSourceOpenAt("/proc/self", "/sys/class/drm");
}

void gpuUsageSourceRead(GpuUsageSource *src, GpuUsageFigures *out) {
  memset(out, 0, sizeof *out);
  if (src == NULL) return;
  int clients = readClients(src);
  int cards = gpuFdinfoSum(src->clients, clients, src->cards, CARDS_MAX);
  int pick = gpuFdinfoPickCard(src->cards, cards);
  uint64_t now = nowNs();
  const char *pdev = NULL;
  bool noEngine = false;
  if (pick >= 0) {
    const GpuFdinfo *card = &src->cards[pick];
    float pct = 0.0f;
    pdev = card->pdev;
    noEngine = gpuFdinfoMainEngine(card) < 0;
    if (src->haveLast && strcmp(src->last.pdev, card->pdev) == 0 &&
        gpuFdinfoUsage(&src->last, card, now - src->lastNs, &pct)) {
      out->haveUsage = true;
      out->usagePct = pct;
    }
    out->haveLocal = gpuFdinfoLocalBytes(card, &out->localBytes);
    out->haveShared = gpuFdinfoSharedBytes(card, &out->sharedBytes);
    snprintf(out->card, sizeof out->card, "%s %s", card->driver, card->pdev);
    out->cardIsGames = cards == 1;
    src->last = *card;
    src->haveLast = true;
    src->lastNs = now;
  } else {
    src->haveLast = false;
  }
  /* The whole card's figures, on AMD, for the card this process has open
   * only: with no graphics card file open (another driver with no
   * statistics, or drawing in software) there are none. The folder is
   * looked for again only when the card changes. */
  if (pdev == NULL) {
    src->sysfs[0] = '\0';
    src->sysfsLooked = false;
    return;
  }
  if (!src->sysfsLooked || strcmp(src->sysfsPdev, pdev) != 0) {
    findSysfs(src, pdev);
    snprintf(src->sysfsPdev, sizeof src->sysfsPdev, "%s", pdev);
    src->sysfsLooked = true;
  }
  if (src->sysfs[0] != '\0') {
    uint64_t busy = 0, used = 0, total = 0;
    /* Only when the driver gives no engine time for this process: the
     * first read, which has no use figure yet, does not show it. */
    if (noEngine && readSysfsNumber(src->sysfs, "gpu_busy_percent", &busy)) {
      out->haveUsage = true;
      out->usageWholeCard = true;
      out->usagePct = (float)(busy > 100 ? 100 : busy);
    }
    if (readSysfsNumber(src->sysfs, "mem_info_vram_used", &used) &&
        readSysfsNumber(src->sysfs, "mem_info_vram_total", &total)) {
      out->haveCardMem = true;
      out->cardUsed = used;
      out->cardTotal = total;
    }
  }
}

void gpuUsageSourceClose(GpuUsageSource *src) {
  free(src);
}

#endif /* __linux__ && !__ANDROID__ */
