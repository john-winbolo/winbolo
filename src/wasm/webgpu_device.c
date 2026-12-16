/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_device
 * Filename:      webgpu_device.c
 * Purpose:
 *   The web client's WebGPU device and its canvas
 *   (webgpu_device.h).
 *
 *   Every callback is AllowSpontaneous: emdawnwebgpu calls
 *   it from the browser's promise as soon as the answer
 *   comes, between the game's frames, so the game never
 *   has to poll for it or wait on it (wgpuInstanceWaitAny
 *   would suspend the page's stack through Asyncify).
 *********************************************************/

#include "webgpu_device.h"

#include <emscripten.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static WebGpuDeviceState s_state = WEBGPU_DEVICE_NONE;
static char s_failure[256];
static WebGpuDeviceFailed s_failedKind;
static char s_adapterInfo[512];
static char s_selector[64];

static WGPUInstance s_instance;
static WGPUAdapter s_adapter;
static WGPUDevice s_device;
static WGPUQueue s_queue;
static WGPUSurface s_surface;
static WGPUTextureFormat s_format = WGPUTextureFormat_Undefined;
#if defined(WINBOLO_WEB_GPU_TESTS)
static bool s_wantTimestamps;

void webGpuDeviceWantTimestamps(void) { s_wantTimestamps = true; }
#endif

/* Counted up by each webGpuDeviceForget, and carried by every callback, so
   an answer about a device let go of is not taken for the one asked for
   after it. */
static int s_generation;
#define GENERATION_OF(u) ((int)(intptr_t)(u))
#define GENERATION_DATA ((void *)(intptr_t)s_generation)

/* The canvas's drawing buffer size as last configured; 0 before. */
static int s_configuredW;
static int s_configuredH;

/* This frame's texture and view, between FrameBegin and FrameEnd. */
static WGPUTexture s_frameTexture;
static WGPUTextureView s_frameView;

static WGPUStringView sv(const char *s) {
  WGPUStringView v;
  v.data = s;
  v.length = WGPU_STRLEN;
  return v;
}

/* Copies a string view, which need not end in a NUL, into dst. */
static void copyView(char *dst, size_t dstSize, WGPUStringView v) {
  size_t n;
  if (dstSize == 0) return;
  if (v.data == NULL) {
    dst[0] = '\0';
    return;
  }
  n = (v.length == WGPU_STRLEN) ? strlen(v.data) : v.length;
  if (n >= dstSize) n = dstSize - 1;
  memcpy(dst, v.data, n);
  dst[n] = '\0';
}

static void fail(WebGpuDeviceFailed kind, const char *what, WGPUStringView why) {
  char reason[200];
  s_failedKind = kind;
  copyView(reason, sizeof reason, why);
  snprintf(s_failure, sizeof s_failure, "%s%s%s", what,
           reason[0] ? ": " : "", reason);
  s_state = WEBGPU_DEVICE_FAILED;
  printf("[webgpu] %s\n", s_failure);
}

static const char *backendName(WGPUBackendType b) {
  switch (b) {
  case WGPUBackendType_WebGPU:   return "WebGPU";
  case WGPUBackendType_D3D11:    return "D3D11";
  case WGPUBackendType_D3D12:    return "D3D12";
  case WGPUBackendType_Metal:    return "Metal";
  case WGPUBackendType_Vulkan:   return "Vulkan";
  case WGPUBackendType_OpenGL:   return "OpenGL";
  case WGPUBackendType_OpenGLES: return "OpenGLES";
  default:                       return "unknown";
  }
}

static const char *adapterTypeName(WGPUAdapterType t) {
  switch (t) {
  case WGPUAdapterType_DiscreteGPU:   return "discrete GPU";
  case WGPUAdapterType_IntegratedGPU: return "integrated GPU";
  case WGPUAdapterType_CPU:           return "CPU";
  default:                            return "unknown type";
  }
}

static void recordAdapterInfo(WGPUAdapter adapter) {
  WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
  char vendor[96], arch[96], device[96], desc[160];
  if (wgpuAdapterGetInfo(adapter, &info) != WGPUStatus_Success) {
    snprintf(s_adapterInfo, sizeof s_adapterInfo, "(no adapter info)");
    return;
  }
  copyView(vendor, sizeof vendor, info.vendor);
  copyView(arch, sizeof arch, info.architecture);
  copyView(device, sizeof device, info.device);
  copyView(desc, sizeof desc, info.description);
  snprintf(s_adapterInfo, sizeof s_adapterInfo,
           "vendor '%s', architecture '%s', device '%s', description '%s', "
           "backend %s, %s",
           vendor, arch, device, desc, backendName(info.backendType),
           adapterTypeName(info.adapterType));
  wgpuAdapterInfoFreeMembers(info);
  printf("[webgpu] adapter: %s\n", s_adapterInfo);
}

static void onDeviceLost(WGPUDevice const *device, WGPUDeviceLostReason reason,
                         WGPUStringView message, void *u1, void *u2) {
  (void)device;
  (void)u2;
  if (GENERATION_OF(u1) != s_generation) return;
  /* A device that never came arrives here too, after the request's own
     callback has already said so. */
  if (s_state == WEBGPU_DEVICE_FAILED) return;
  char what[64];
  snprintf(what, sizeof what, "WebGPU device lost (reason %d)", (int)reason);
  fail(WEBGPU_FAILED_LOST, what, message);
}

/* The first few errors no error scope caught; a mistake made every frame
   would otherwise fill the console. */
static void onUncapturedError(WGPUDevice const *device, WGPUErrorType type,
                              WGPUStringView message, void *u1, void *u2) {
  static int said;
  char text[300];
  (void)device;
  (void)u1;
  (void)u2;
  if (said >= 10) return;
  said++;
  copyView(text, sizeof text, message);
  printf("[webgpu] error %d: %s%s\n", (int)type, text,
         said == 10 ? " (no more errors will be shown)" : "");
}

/* Makes the surface on the canvas and picks its format once the device is
   here. False, with the state failed, when the canvas cannot take it. */
static bool makeSurface(void) {
  WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas =
      WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
  WGPUSurfaceDescriptor desc = WGPU_SURFACE_DESCRIPTOR_INIT;
  WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;

  canvas.selector = sv(s_selector);
  desc.nextInChain = &canvas.chain;
  desc.label = sv("winbolo 3D canvas");
  s_surface = wgpuInstanceCreateSurface(s_instance, &desc);
  if (s_surface == NULL) {
    fail(WEBGPU_FAILED_NO_CANVAS, "the canvas has no WebGPU context", sv(s_selector));
    return false;
  }
  if (wgpuSurfaceGetCapabilities(s_surface, s_adapter, &caps) ==
          WGPUStatus_Success &&
      caps.formatCount > 0) {
    s_format = caps.formats[0];
  } else {
    s_format = WGPUTextureFormat_BGRA8Unorm;
  }
  wgpuSurfaceCapabilitiesFreeMembers(caps);
  return true;
}

static void onDevice(WGPURequestDeviceStatus status, WGPUDevice device,
                     WGPUStringView message, void *u1, void *u2) {
  (void)u2;
  if (GENERATION_OF(u1) != s_generation) {
    if (device != NULL) wgpuDeviceRelease(device);
    return;
  }
  if (status != WGPURequestDeviceStatus_Success || device == NULL) {
    fail(WEBGPU_FAILED_REFUSED, "WebGPU device refused", message);
    return;
  }
  s_device = device;
  s_queue = wgpuDeviceGetQueue(device);
  if (!makeSurface()) return;
  s_state = WEBGPU_DEVICE_READY;
  printf("[webgpu] device ready, canvas format %d\n", (int)s_format);
}

static void onAdapter(WGPURequestAdapterStatus status, WGPUAdapter adapter,
                      WGPUStringView message, void *u1, void *u2) {
  WGPUDeviceDescriptor desc = WGPU_DEVICE_DESCRIPTOR_INIT;
  WGPURequestDeviceCallbackInfo cb = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
  (void)u2;
  if (GENERATION_OF(u1) != s_generation) {
    if (adapter != NULL) wgpuAdapterRelease(adapter);
    return;
  }
  if (status != WGPURequestAdapterStatus_Success || adapter == NULL) {
    fail(WEBGPU_FAILED_NO_ADAPTER, "no WebGPU adapter", message);
    return;
  }
  s_adapter = adapter;
  recordAdapterInfo(adapter);

  /* The features SDL's GPU functions on the web (sdl_gpu_web.c) use where
     the adapter has them; 32-bit float filtering is the one they cannot do
     without. */
  static const WGPUFeatureName wanted[] = {
      WGPUFeatureName_Float32Filterable,
      WGPUFeatureName_DepthClipControl,
      WGPUFeatureName_Depth32FloatStencil8,
      WGPUFeatureName_TextureCompressionBC,
      WGPUFeatureName_RG11B10UfloatRenderable,
  };
#if defined(WINBOLO_WEB_GPU_TESTS)
  static WGPUFeatureName features[sizeof wanted / sizeof wanted[0] + 1];
#else
  static WGPUFeatureName features[sizeof wanted / sizeof wanted[0]];
#endif
  size_t featureCount = 0;
  for (size_t i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {
    if (wgpuAdapterHasFeature(adapter, wanted[i])) features[featureCount++] = wanted[i];
  }
#if defined(WINBOLO_WEB_GPU_TESTS)
  /* Timestamps for the GPU time of each pass (webGpuDeviceWantTimestamps). */
  if (s_wantTimestamps && wgpuAdapterHasFeature(adapter, WGPUFeatureName_TimestampQuery)) {
    features[featureCount++] = WGPUFeatureName_TimestampQuery;
  }
  printf("[webgpu] timestamp queries: %s\n",
         !s_wantTimestamps ? "not asked for"
         : wgpuAdapterHasFeature(adapter, WGPUFeatureName_TimestampQuery)
             ? "asked for"
             : "the adapter has none");
#endif
  desc.requiredFeatureCount = featureCount;
  desc.requiredFeatures = features;
  desc.label = sv("winbolo device");
  desc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
  desc.deviceLostCallbackInfo.callback = onDeviceLost;
  desc.deviceLostCallbackInfo.userdata1 = GENERATION_DATA;
  desc.uncapturedErrorCallbackInfo.callback = onUncapturedError;
  cb.mode = WGPUCallbackMode_AllowSpontaneous;
  cb.callback = onDevice;
  cb.userdata1 = GENERATION_DATA;
  wgpuAdapterRequestDevice(adapter, &desc, cb);
}

/* Whether the browser offers WebGPU at all; asked before making an
   instance so a browser without it fails with a plain reason. */
EM_JS(int, webGpuDeviceBrowserHas, (void), {
  return (typeof navigator !== 'undefined' && !!navigator.gpu) ? 1 : 0;
});

void webGpuDeviceRequest(const char *canvasSelector) {
  WGPURequestAdapterOptions opts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
  WGPURequestAdapterCallbackInfo cb = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;

  if (s_state != WEBGPU_DEVICE_NONE) return;
  snprintf(s_selector, sizeof s_selector, "%s", canvasSelector);
  if (!webGpuDeviceBrowserHas()) {
    fail(WEBGPU_FAILED_NO_WEBGPU, "this browser has no WebGPU (navigator.gpu is missing)",
         sv(""));
    return;
  }
  if (s_instance == NULL) s_instance = wgpuCreateInstance(NULL);
  if (s_instance == NULL) {
    fail(WEBGPU_FAILED_NO_INSTANCE, "could not make a WebGPU instance", sv(""));
    return;
  }
  s_state = WEBGPU_DEVICE_ASKING;
  opts.powerPreference = WGPUPowerPreference_HighPerformance;
  cb.mode = WGPUCallbackMode_AllowSpontaneous;
  cb.callback = onAdapter;
  cb.userdata1 = GENERATION_DATA;
  wgpuInstanceRequestAdapter(s_instance, &opts, cb);
}

WebGpuDeviceState webGpuDeviceState(void) { return s_state; }

const char *webGpuDeviceFailure(void) {
  return s_state == WEBGPU_DEVICE_FAILED ? s_failure : "";
}

WebGpuDeviceFailed webGpuDeviceFailedKind(void) {
  return s_state == WEBGPU_DEVICE_FAILED ? s_failedKind : WEBGPU_FAILED_NONE;
}

const char *webGpuDeviceAdapterInfo(void) { return s_adapterInfo; }

WGPUDevice webGpuDeviceGet(void) {
  return s_state == WEBGPU_DEVICE_READY ? s_device : NULL;
}

WGPUQueue webGpuDeviceQueue(void) {
  return s_state == WEBGPU_DEVICE_READY ? s_queue : NULL;
}

WGPUTextureFormat webGpuDeviceSurfaceFormat(void) { return s_format; }

WGPUTextureView webGpuDeviceFrameBegin(int width, int height) {
  WGPUSurfaceTexture st = WGPU_SURFACE_TEXTURE_INIT;

  if (s_state != WEBGPU_DEVICE_READY || width <= 0 || height <= 0) {
    return NULL;
  }
  if (width != s_configuredW || height != s_configuredH) {
    WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
    config.device = s_device;
    config.format = s_format;
    config.usage = WGPUTextureUsage_RenderAttachment;
    config.width = (uint32_t)width;
    config.height = (uint32_t)height;
    config.alphaMode = WGPUCompositeAlphaMode_Opaque;
    config.presentMode = WGPUPresentMode_Fifo;
    /* Also sets the canvas's width and height attributes. */
    wgpuSurfaceConfigure(s_surface, &config);
    s_configuredW = width;
    s_configuredH = height;
  }
  wgpuSurfaceGetCurrentTexture(s_surface, &st);
  if (st.texture == NULL ||
      (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
       st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal)) {
    if (st.texture != NULL) wgpuTextureRelease(st.texture);
    return NULL;
  }
  s_frameTexture = st.texture;
  s_frameView = wgpuTextureCreateView(st.texture, NULL);
  if (s_frameView == NULL) {
    wgpuTextureRelease(s_frameTexture);
    s_frameTexture = NULL;
  }
  return s_frameView;
}

void webGpuDeviceFrameEnd(void) {
  if (s_frameView != NULL) wgpuTextureViewRelease(s_frameView);
  if (s_frameTexture != NULL) wgpuTextureRelease(s_frameTexture);
  s_frameView = NULL;
  s_frameTexture = NULL;
}

void webGpuDeviceForget(void) {
  if (s_state != WEBGPU_DEVICE_FAILED) return;
  webGpuDeviceFrameEnd();
  if (s_surface != NULL) {
    wgpuSurfaceUnconfigure(s_surface);
    wgpuSurfaceRelease(s_surface);
  }
  if (s_queue != NULL) wgpuQueueRelease(s_queue);
  if (s_device != NULL) wgpuDeviceRelease(s_device);
  if (s_adapter != NULL) wgpuAdapterRelease(s_adapter);
  s_surface = NULL;
  s_queue = NULL;
  s_device = NULL;
  s_adapter = NULL;
  s_configuredW = s_configuredH = 0;
  s_failure[0] = '\0';
  s_failedKind = WEBGPU_FAILED_NONE;
  s_generation++;
  s_state = WEBGPU_DEVICE_NONE;
}
