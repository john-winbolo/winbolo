/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_device
 * Filename:      webgpu_device.h
 * Purpose:
 *   The web client's WebGPU device, made through
 *   Emscripten's emdawnwebgpu port (webgpu.h), and the
 *   picture it draws into on a canvas of its own. The game
 *   draws 2D on SDL's WebGL canvas; one canvas cannot hold
 *   both kinds of context, so WebGPU gets a second one.
 *
 *   The adapter and the device are asked for once, the
 *   first time webGpuDeviceRequest is called, and arrive
 *   later through the browser's promises: nothing here
 *   waits, so nothing holds up the game. Where the browser
 *   has no WebGPU, refuses an adapter or a device, or loses
 *   the device later, the state becomes failed and
 *   webGpuDeviceFailure says why, until webGpuDeviceForget
 *   lets the next request try again.
 *
 *   Main thread only, like every WebGPU object in a page.
 *********************************************************/

#ifndef WEBGPU_DEVICE_H
#define WEBGPU_DEVICE_H

#include <stdbool.h>
#include <webgpu/webgpu.h>

typedef enum {
  WEBGPU_DEVICE_NONE = 0, /* not asked for yet */
  WEBGPU_DEVICE_ASKING,   /* adapter or device on its way */
  WEBGPU_DEVICE_READY,    /* device and canvas ready to draw */
  WEBGPU_DEVICE_FAILED    /* none to be had, or lost: stays so until
                             webGpuDeviceForget */
} WebGpuDeviceState;

/* Asks for an adapter and a device, the first time only, for drawing on
   the canvas the CSS selector names (which must exist when the device
   arrives). Returns at once. */
void webGpuDeviceRequest(const char *canvasSelector);

WebGpuDeviceState webGpuDeviceState(void);

/* What failed, for the reason a player is told in their own language
   (webGpuDeviceFailure has the browser's own words, for the console). */
typedef enum {
  WEBGPU_FAILED_NONE = 0,   /* not failed */
  WEBGPU_FAILED_NO_WEBGPU,  /* the browser has no WebGPU at all */
  WEBGPU_FAILED_NO_INSTANCE,/* a WebGPU instance could not be made */
  WEBGPU_FAILED_NO_ADAPTER, /* the browser gave no adapter */
  WEBGPU_FAILED_REFUSED,    /* the adapter refused a device */
  WEBGPU_FAILED_NO_CANVAS,  /* the canvas has no WebGPU context */
  WEBGPU_FAILED_LOST        /* the device was lost after it came */
} WebGpuDeviceFailed;

/* Why the state is failed, or "" while it is not. */
const char *webGpuDeviceFailure(void);

/* What failed, or WEBGPU_FAILED_NONE while the state is not failed. */
WebGpuDeviceFailed webGpuDeviceFailedKind(void);

/* The adapter's vendor, architecture, description and backend, as one
   line, or "" before the adapter arrives. */
const char *webGpuDeviceAdapterInfo(void);

/* After a failure, lets go of everything that was had and puts the state
   back to not asked for, so that the next webGpuDeviceRequest asks the
   browser again (a lost device can often be had again). Does nothing in
   any other state. Every SDL device made on the old one must be gone
   first. */
void webGpuDeviceForget(void);

#if defined(WINBOLO_WEB_GPU_TESTS)
/* Asks for the adapter's timestamp queries with the device, where it has
   them, for the GPU time of each pass (sdl_gpu_web.c's pass timing).
   Called before webGpuDeviceRequest. */
void webGpuDeviceWantTimestamps(void);
#endif

/* NULL until the state is ready. */
WGPUDevice webGpuDeviceGet(void);
WGPUQueue webGpuDeviceQueue(void);

/* The canvas's texture format (the browser's preferred one). */
WGPUTextureFormat webGpuDeviceSurfaceFormat(void);

/* Starts a frame on the canvas at width x height device pixels, sizing
   the canvas's drawing buffer to that first if it differs. Returns this
   frame's texture view to draw into, or NULL when there is no device or
   no texture to be had. A non-NULL view must be followed by
   webGpuDeviceFrameEnd once the frame's work is submitted. */
WGPUTextureView webGpuDeviceFrameBegin(int width, int height);

/* Gives back the frame's texture and view. There is no present call on
   the web: the browser shows what was submitted to the canvas's texture
   when the page's script next returns to it, with whatever SDL drew on
   its own canvas in the same turn. */
void webGpuDeviceFrameEnd(void);

#endif /* WEBGPU_DEVICE_H */
