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
 *Name:          GPU Usage (Windows)
 *Filename:      gpu_usage_win.c
 *Purpose:
 *  The figures of gpu_usage.h on Windows.
 *
 *  3D engine use: the "GPU Engine" performance counter set's
 *  Utilization Percentage, read through PDH for every
 *  instance, and summed over this process's instances of
 *  the 3D engine type. An instance is named
 *    pid_<pid>_luid_0x<high>_0x<low>_phys_<n>_eng_<n>_engtype_3D
 *  (the form Windows uses; the parts are matched by text):
 *  the process id picks this process, the LUID the card,
 *  and the engine type the 3D engine. It is a rate, so the
 *  first read after starting has none.
 *
 *  Video memory: DXGI's IDXGIAdapter3::QueryVideoMemoryInfo
 *  on the card, for its local (on the card) and non-local
 *  (shared system memory) segment groups. The figures are
 *  this process's own: what it uses and the budget the
 *  system gives it. The card is the one whose name matches
 *  the name SDL gives its GPU device (SDL's Direct3D 12
 *  backend names the device from the same DXGI adapter
 *  description); when there is no such name or no match, the
 *  system's high-performance card, which is the one SDL asks
 *  for, and the figures say so.
 *
 *  Everything here runs on the reading thread, once a
 *  second.
 *********************************************************/

#if defined(_WIN32)

#include "gpu_usage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi1_6.h>

/* The interfaces asked for, as dxgi.h, dxgi1_4.h and dxgi1_6.h give them,
 * kept here so no GUID library is needed. */
static const GUID kIidFactory1 = {
    0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
static const GUID kIidAdapter1 = {
    0x29038f61, 0x3839, 0x4626, {0x91, 0xfd, 0x08, 0x68, 0x79, 0x01, 0x1a, 0x05}};
static const GUID kIidFactory6 = {
    0xc1b6694f, 0xff09, 0x44a9, {0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17}};
static const GUID kIidAdapter3 = {
    0x645967a4, 0x1392, 0x4310, {0xa7, 0x98, 0x80, 0x53, 0xce, 0x3e, 0x93, 0xfd}};

struct GpuUsageSource {
  PDH_HQUERY     query;
  PDH_HCOUNTER   counter;
  bool           haveCounter;
  unsigned long  pid;
  bool           haveLuid;       /* the card's LUID is known */
  uint32_t       luidHigh, luidLow;
  int            collections;    /* PdhCollectQueryData calls made */
  IDXGIAdapter3 *adapter;
  char           card[128];
  bool           cardIsGames;
  PDH_FMT_COUNTERVALUE_ITEM_W *items;
  DWORD          itemsBytes;
};

/* The adapter's name as UTF-8. */
static void adapterName(const DXGI_ADAPTER_DESC1 *desc, char *out,
                        size_t outSize) {
  out[0] = '\0';
  if (WideCharToMultiByte(CP_UTF8, 0, desc->Description, -1, out,
                          (int)outSize, NULL, NULL) == 0) {
    out[0] = '\0';
  }
}

/* Keeps adapter as the source's card, with its name and LUID; adapter's
 * reference is taken over. An adapter that cannot be kept leaves the source
 * as it was, so the name and LUID are always those of the card kept. */
static void useAdapter(GpuUsageSource *src, IDXGIAdapter1 *adapter,
                       bool isGames) {
  DXGI_ADAPTER_DESC1 desc;
  IDXGIAdapter3 *three = NULL;
  if (FAILED(IDXGIAdapter1_GetDesc1(adapter, &desc))) {
    IDXGIAdapter1_Release(adapter);
    return;
  }
  if (FAILED(IDXGIAdapter1_QueryInterface(adapter, &kIidAdapter3,
                                          (void **)&three)) ||
      three == NULL) {
    IDXGIAdapter1_Release(adapter);
    return;
  }
  src->adapter = three;
  IDXGIAdapter1_Release(adapter);
  adapterName(&desc, src->card, sizeof src->card);
  src->cardIsGames = isGames;
  src->haveLuid = true;
  src->luidHigh = (uint32_t)desc.AdapterLuid.HighPart;
  src->luidLow = (uint32_t)desc.AdapterLuid.LowPart;
}

/* The card SDL draws with: by name when SDL gave one, else the
 * high-performance card SDL's Direct3D 12 backend asks for, else the first
 * that is not the software one. */
static void findAdapter(GpuUsageSource *src, const char *deviceName) {
  IDXGIFactory1 *factory = NULL;
  IDXGIFactory6 *six = NULL;
  IDXGIAdapter1 *adapter = NULL;
  if (FAILED(CreateDXGIFactory1(&kIidFactory1, (void **)&factory))) return;
  if (deviceName != NULL) {
    for (UINT i = 0;
         IDXGIFactory1_EnumAdapters1(factory, i, &adapter) == S_OK; i++) {
      DXGI_ADAPTER_DESC1 desc;
      char name[128];
      if (SUCCEEDED(IDXGIAdapter1_GetDesc1(adapter, &desc))) {
        adapterName(&desc, name, sizeof name);
        if (strcmp(name, deviceName) == 0) {
          useAdapter(src, adapter, true);
          adapter = NULL;
          break;
        }
      }
      IDXGIAdapter1_Release(adapter);
      adapter = NULL;
    }
  }
  if (src->adapter == NULL &&
      SUCCEEDED(IDXGIFactory1_QueryInterface(factory, &kIidFactory6,
                                             (void **)&six))) {
    if (SUCCEEDED(IDXGIFactory6_EnumAdapterByGpuPreference(
            six, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, &kIidAdapter1,
            (void **)&adapter))) {
      useAdapter(src, adapter, false);
      adapter = NULL;
    }
    IDXGIFactory6_Release(six);
  }
  for (UINT i = 0; src->adapter == NULL &&
                   IDXGIFactory1_EnumAdapters1(factory, i, &adapter) == S_OK;
       i++) {
    DXGI_ADAPTER_DESC1 desc;
    if (SUCCEEDED(IDXGIAdapter1_GetDesc1(adapter, &desc)) &&
        (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
      useAdapter(src, adapter, false);
    } else {
      IDXGIAdapter1_Release(adapter);
    }
    adapter = NULL;
  }
  IDXGIFactory1_Release(factory);
}

GpuUsageSource *gpuUsageSourceOpen(const char *deviceName) {
  GpuUsageSource *src = (GpuUsageSource *)calloc(1, sizeof *src);
  if (src == NULL) return NULL;
  src->pid = (unsigned long)GetCurrentProcessId();
  findAdapter(src, deviceName);
  if (PdhOpenQueryW(NULL, 0, &src->query) == ERROR_SUCCESS) {
    /* Every instance: this process's are picked out by name, as a wildcard
     * over part of an instance name is not documented to work. */
    if (PdhAddEnglishCounterW(src->query,
                              L"\\GPU Engine(*)\\Utilization Percentage", 0,
                              &src->counter) == ERROR_SUCCESS) {
      /* Nothing is collected here: the reading thread's first read is the
       * first collection, and a rate needs a second a second later. */
      src->haveCounter = true;
    } else {
      PdhCloseQuery(src->query);
      src->query = NULL;
    }
  }
  return src;
}

/* An instance name, all ASCII, as narrow text for gpuUsageEngineMatch.
 * False for a name too long or not ASCII, which is no engine of ours. */
static bool narrowName(const wchar_t *name, char *out, size_t outSize) {
  size_t i = 0;
  if (name == NULL) return false;
  for (; name[i] != L'\0'; i++) {
    if (i + 1 >= outSize || name[i] > 0x7f) return false;
    out[i] = (char)name[i];
  }
  out[i] = '\0';
  return true;
}

/* This process's 3D engine use, summed over its instances on the card (on
 * any card when none on it is found). False when there is no figure: the
 * first collection, which has nothing to make a rate from, or no instance
 * with a valid value. */
static bool readUsage(GpuUsageSource *src, float *pct) {
  DWORD bytes = 0, count = 0;
  PDH_STATUS status;
  if (!src->haveCounter || PdhCollectQueryData(src->query) != ERROR_SUCCESS) {
    return false;
  }
  if (++src->collections < 2) return false;
  status = PdhGetFormattedCounterArrayW(src->counter,
                                        PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                        &bytes, &count, NULL);
  if (status != (PDH_STATUS)PDH_MORE_DATA || bytes == 0) return false;
  if (bytes > src->itemsBytes) {
    void *grown = realloc(src->items, bytes);
    if (grown == NULL) return false;
    src->items = (PDH_FMT_COUNTERVALUE_ITEM_W *)grown;
    src->itemsBytes = bytes;
  }
  bytes = src->itemsBytes;
  if (PdhGetFormattedCounterArrayW(src->counter,
                                   PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes,
                                   &count, src->items) != ERROR_SUCCESS) {
    return false;
  }
  bool anyValid = false;
  for (int pass = 0; pass < 2; pass++) {
    double sum = 0.0;
    bool found = false;
    for (DWORD i = 0; i < count; i++) {
      const PDH_FMT_COUNTERVALUE_ITEM_W *item = &src->items[i];
      char name[256];
      if (item->FmtValue.CStatus != PDH_CSTATUS_VALID_DATA &&
          item->FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) {
        continue;
      }
      anyValid = true;
      if (narrowName(item->szName, name, sizeof name) &&
          gpuUsageEngineMatch(name, src->pid, pass == 0 && src->haveLuid,
                              src->luidHigh, src->luidLow)) {
        sum += item->FmtValue.doubleValue;
        found = true;
      }
    }
    if (found) {
      *pct = (float)(sum > 100.0 ? 100.0 : sum);
      return true;
    }
  }
  /* Valid readings but no 3D engine instance for this process: it has not
   * used the card yet, which is a use of 0. */
  *pct = 0.0f;
  return anyValid;
}

void gpuUsageSourceRead(GpuUsageSource *src, GpuUsageFigures *out) {
  memset(out, 0, sizeof *out);
  if (src == NULL) return;
  float pct = 0.0f;
  if (readUsage(src, &pct)) {
    out->haveUsage = true;
    out->usagePct = pct;
  }
  if (src->adapter != NULL) {
    DXGI_QUERY_VIDEO_MEMORY_INFO info;
    if (SUCCEEDED(IDXGIAdapter3_QueryVideoMemoryInfo(
            src->adapter, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
      out->haveLocal = true;
      out->localBytes = info.CurrentUsage;
      out->haveLocalBudget = info.Budget > 0;
      out->localBudget = info.Budget;
    }
    if (SUCCEEDED(IDXGIAdapter3_QueryVideoMemoryInfo(
            src->adapter, 0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &info))) {
      out->haveShared = true;
      out->sharedBytes = info.CurrentUsage;
      out->haveSharedBudget = info.Budget > 0;
      out->sharedBudget = info.Budget;
    }
  }
  if (out->haveUsage || out->haveLocal || out->haveShared) {
    snprintf(out->card, sizeof out->card, "%s", src->card);
    out->cardIsGames = src->cardIsGames || src->card[0] == '\0';
  }
}

void gpuUsageSourceClose(GpuUsageSource *src) {
  if (src == NULL) return;
  if (src->query != NULL) PdhCloseQuery(src->query);
  if (src->adapter != NULL) IDXGIAdapter3_Release(src->adapter);
  free(src->items);
  free(src);
}

#endif /* _WIN32 */
