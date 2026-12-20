/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          web_gpu_refusal
 * Filename:      web_gpu_refusal.c
 * Purpose:
 *   Work the browser turned away (web_gpu_refusal.h).
 *********************************************************/

#include "web_gpu_refusal.h"

#include <stdlib.h>
#include <string.h>

struct WebGpuRefusal {
  int  holds;
  bool refused;
  char why[160];
};

WebGpuRefusal *webGpuRefusalNew(void) {
  WebGpuRefusal *r = (WebGpuRefusal *)calloc(1, sizeof *r);
  if (r != NULL) r->holds = 1;
  return r;
}

WebGpuRefusal *webGpuRefusalHold(WebGpuRefusal *r) {
  if (r != NULL) r->holds++;
  return r;
}

void webGpuRefusalAnswer(WebGpuRefusal *r, bool error, const char *why,
                         size_t len) {
  if (r == NULL) return;
  if (error && !r->refused) {
    if (why == NULL) len = 0;
    if (len > sizeof r->why - 1) len = sizeof r->why - 1;
    if (len > 0) memcpy(r->why, why, len);
    r->why[len] = '\0';
    r->refused = true;
  }
  webGpuRefusalDrop(r);
}

void webGpuRefusalDrop(WebGpuRefusal *r) {
  if (r != NULL && --r->holds == 0) free(r);
}

bool webGpuRefused(const WebGpuRefusal *r) {
  return r != NULL && r->refused;
}

const char *webGpuRefusalWhy(const WebGpuRefusal *r) {
  return r != NULL ? r->why : "";
}
