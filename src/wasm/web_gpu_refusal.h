/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          web_gpu_refusal
 * Filename:      web_gpu_refusal.h
 * Purpose:
 *   Work the browser turned away. WebGPU takes a command
 *   buffer it finds invalid, or has no memory for, without
 *   a word, and reports the error later through an error
 *   scope. sdl_gpu_web.c scopes every submit and keeps the
 *   report here; once there has been one the device takes
 *   no more work: its next command buffer cannot be had and
 *   its next submit fails, so the 3D view counts failed
 *   frames and goes back to the classic view as it does
 *   for a lost device.
 *
 *   Shared by the device and every report still to come,
 *   which may come after the device is gone, and freed by
 *   whichever lets go last. Plain C with nothing of WebGPU
 *   in it, so the unit tests use it as the web client does.
 *********************************************************/

#ifndef WEB_GPU_REFUSAL_H
#define WEB_GPU_REFUSAL_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct WebGpuRefusal WebGpuRefusal;

/* A record with nothing refused, held once, by the device; NULL with no
 * memory, which every call below takes as a record that never refuses. */
WebGpuRefusal *webGpuRefusalNew(void);
/* Holds r once more, for a report to come; gives r. */
WebGpuRefusal *webGpuRefusalHold(WebGpuRefusal *r);
/* A report has come, an error or none, with WebGPU's message (len bytes of
 * why, which need not end in a nul); lets go of the hold it had. */
void webGpuRefusalAnswer(WebGpuRefusal *r, bool error, const char *why,
                         size_t len);
/* Lets go of a hold. */
void webGpuRefusalDrop(WebGpuRefusal *r);
/* Whether any report was an error. */
bool webGpuRefused(const WebGpuRefusal *r);
/* The first error's message, "" for none. */
const char *webGpuRefusalWhy(const WebGpuRefusal *r);

#ifdef __cplusplus
}
#endif

#endif /* WEB_GPU_REFUSAL_H */
