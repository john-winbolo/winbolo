/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_page
 * Filename:      webgpu_page.c
 * Purpose:
 *   The page's WebGPU canvas, the device behind it, and
 *   showing a picture made with SDL's GPU functions on it
 *   (webgpu_page.h).
 *
 *   Page layout. SDL's window fills the page
 *   (SDL_SetWindowFillDocument): SDL moves every other child
 *   of <body> into a hidden element and makes its canvas a
 *   fixed child of <body> at the top left, sized to the
 *   browser window in CSS pixels. This canvas therefore goes
 *   on <html>, before <body>, where SDL never looks: fixed
 *   at the same place, so it is drawn first and SDL's canvas
 *   is drawn over it. It takes no pointer events, so the
 *   mouse and keyboard reach SDL's canvas as before.
 *********************************************************/

/* First: it must come before SDL_gpu.h. */
#include "sdl_gpu_web_internal.h"

#include "webgpu_page.h"

#include <emscripten.h>
#include <stdio.h>

#include "webgpu_device.h"

#define PAGE_CANVAS_SELECTOR "#wbgpu3d"

EM_JS(void, webGpuPageMakeCanvasJs, (void), {
  if (document.getElementById('wbgpu3d')) return;
  var c = document.createElement('canvas');
  c.id = 'wbgpu3d';
  c.setAttribute('aria-hidden', 'true');
  c.style.position = 'fixed';
  c.style.left = '0px';
  c.style.top = '0px';
  c.style.width = '1px';
  c.style.height = '1px';
  c.style.pointerEvents = 'none';
  c.style.display = 'none';
  c.width = 1;
  c.height = 1;
  document.documentElement.insertBefore(c, document.body);
});

EM_JS(void, webGpuPageShowCanvasJs, (int on), {
  var c = document.getElementById('wbgpu3d');
  var game = Module.canvas || document.getElementById('canvas');
  if (c) c.style.display = on ? 'block' : 'none';
  if (game) game.style.background = on ? "transparent" : "";
  /* No focus ring on the game's canvas while this one shows through it:
     Edge and Chrome draw a canvas that has its ring (once a key is pressed
     after a click has given it the focus) without its see-through parts,
     so the 3D picture under it went black. */
  if (game) game.style.outline = on ? "none" : "";
});

/* The size packed as width << 16 | height, or 0. */
EM_JS(int, webGpuPageFitCanvasJs, (void), {
  var c = document.getElementById('wbgpu3d');
  var game = Module.canvas || document.getElementById('canvas');
  if (!c || !game || document.hidden) return 0;
  var r = game.getBoundingClientRect();
  if (r.width <= 0 || r.height <= 0) return 0;
  var left = r.left + 'px', top = r.top + 'px';
  var width = r.width + 'px', height = r.height + 'px';
  if (c.style.left !== left) c.style.left = left;
  if (c.style.top !== top) c.style.top = top;
  if (c.style.width !== width) c.style.width = width;
  if (c.style.height !== height) c.style.height = height;
  var ratio = window.devicePixelRatio || 1;
  var w = Math.min(Math.max(Math.round(r.width * ratio), 1), 16384);
  var h = Math.min(Math.max(Math.round(r.height * ratio), 1), 16384);
  return (w << 16) | h;
});

static bool s_canvasShown;

void webGpuPageMakeCanvas(void) { webGpuPageMakeCanvasJs(); }

void webGpuPageShowCanvas(bool shown) {
  webGpuPageMakeCanvasJs();
  webGpuPageShowCanvasJs(shown ? 1 : 0);
  s_canvasShown = shown;
}

bool webGpuPageFitCanvas(int *width, int *height) {
  int packed = webGpuPageFitCanvasJs();
  if (packed == 0) return false;
  *width = (packed >> 16) & 0xFFFF;
  *height = packed & 0xFFFF;
  return true;
}

void webGpuPageRequestDevice(void) {
  webGpuPageMakeCanvasJs();
  webGpuDeviceRequest(PAGE_CANVAS_SELECTOR);
}

bool webGpuPageDeviceReady(void) {
  return webGpuDeviceState() == WEBGPU_DEVICE_READY;
}

bool webGpuPageDeviceFailed(const char **why) {
  bool failed = webGpuDeviceState() == WEBGPU_DEVICE_FAILED;
  if (why != NULL) *why = failed ? webGpuDeviceFailure() : "";
  return failed;
}

/* ---- Drawing a texture on the canvas ---- */

static const char kShowWgsl[] =
    "@group(0) @binding(0) var picture : texture_2d<f32>;\n"
    "@group(0) @binding(1) var blend : sampler;\n"
    "struct Out {\n"
    "  @builtin(position) pos : vec4f,\n"
    "  @location(0) uv : vec2f,\n"
    "};\n"
    "@vertex fn vs(@builtin(vertex_index) i : u32) -> Out {\n"
    "  let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));\n"
    "  var o : Out;\n"
    "  o.pos = vec4f(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);\n"
    "  o.uv = p;\n"
    "  return o;\n"
    "}\n"
    "@fragment fn fs(i : Out) -> @location(0) vec4f {\n"
    "  return vec4f(textureSample(picture, blend, i.uv).rgb, 1.0);\n"
    "}\n";

static WGPUDevice s_pipelineDevice;
static WGPURenderPipeline s_pipeline;
static WGPUBindGroupLayout s_layout;
static WGPUSampler s_sampler;

static WGPUStringView sv(const char *s) {
  WGPUStringView v;
  v.data = s;
  v.length = WGPU_STRLEN;
  return v;
}

static bool makePipeline(WGPUDevice device) {
  if (s_pipeline != NULL && s_pipelineDevice == device) return true;
  WGPUBindGroupLayoutEntry entries[2] = {WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT,
                                         WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT};
  entries[0].binding = 0;
  entries[0].visibility = WGPUShaderStage_Fragment;
  entries[0].texture.sampleType = WGPUTextureSampleType_Float;
  entries[0].texture.viewDimension = WGPUTextureViewDimension_2D;
  entries[1].binding = 1;
  entries[1].visibility = WGPUShaderStage_Fragment;
  entries[1].sampler.type = WGPUSamplerBindingType_Filtering;
  WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  ld.entryCount = 2;
  ld.entries = entries;
  s_layout = wgpuDeviceCreateBindGroupLayout(device, &ld);
  WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pld.bindGroupLayoutCount = 1;
  pld.bindGroupLayouts = &s_layout;
  WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(device, &pld);

  WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
  wgsl.code = sv(kShowWgsl);
  WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  md.nextInChain = &wgsl.chain;
  md.label = sv("page picture");
  WGPUShaderModule module = wgpuDeviceCreateShaderModule(device, &md);
  WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
  target.format = webGpuDeviceSurfaceFormat();
  WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
  fragment.module = module;
  fragment.entryPoint = sv("fs");
  fragment.targetCount = 1;
  fragment.targets = &target;
  WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  pd.label = sv("page picture");
  pd.layout = layout;
  pd.vertex.module = module;
  pd.vertex.entryPoint = sv("vs");
  pd.fragment = &fragment;
  s_pipeline = wgpuDeviceCreateRenderPipeline(device, &pd);
  wgpuShaderModuleRelease(module);
  wgpuPipelineLayoutRelease(layout);

  WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
  sd.magFilter = WGPUFilterMode_Linear;
  sd.minFilter = WGPUFilterMode_Linear;
  s_sampler = wgpuDeviceCreateSampler(device, &sd);
  s_pipelineDevice = device;
  return s_pipeline != NULL && s_sampler != NULL;
}

void webGpuPageForgetDevice(void) {
  if (s_pipeline != NULL) wgpuRenderPipelineRelease(s_pipeline);
  if (s_layout != NULL) wgpuBindGroupLayoutRelease(s_layout);
  if (s_sampler != NULL) wgpuSamplerRelease(s_sampler);
  s_pipeline = NULL;
  s_layout = NULL;
  s_sampler = NULL;
  s_pipelineDevice = NULL;
  webGpuDeviceForget();
}

bool webGpuPageShowTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture) {
  return webGpuPageShowTextureIn(device, texture, NULL, 0, 0);
}

bool webGpuPageShowTextureIn(SDL_GPUDevice *device, SDL_GPUTexture *texture,
                             const SDL_FRect *rect, int outW, int outH) {
  WGPUDevice wdevice = webSdlGpuDeviceHandle(device);
  WGPUTextureView picture = webSdlGpuTextureSampleView(texture);
  int w = 0, h = 0;
  if (wdevice == NULL || picture == NULL || !s_canvasShown) return false;
  if (!webGpuPageFitCanvas(&w, &h)) return false;
  if (!makePipeline(wdevice)) return false;
  WGPUTextureView view = webGpuDeviceFrameBegin(w, h);
  if (view == NULL) return false;

  WGPUBindGroupEntry ge[2] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
  ge[0].binding = 0;
  ge[0].textureView = picture;
  ge[1].binding = 1;
  ge[1].sampler = s_sampler;
  WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  gd.layout = s_layout;
  gd.entryCount = 2;
  gd.entries = ge;
  WGPUBindGroup group = wgpuDeviceCreateBindGroup(wdevice, &gd);

  WGPURenderPassColorAttachment colour = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  colour.view = view;
  colour.loadOp = WGPULoadOp_Clear;
  colour.storeOp = WGPUStoreOp_Store;
  WGPURenderPassDescriptor pass = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  pass.colorAttachmentCount = 1;
  pass.colorAttachments = &colour;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(wdevice, NULL);
  WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &pass);
  wgpuRenderPassEncoderSetPipeline(rp, s_pipeline);
  wgpuRenderPassEncoderSetBindGroup(rp, 0, group, 0, NULL);
  if (rect != NULL && outW > 0 && outH > 0) {
    /* rect in the canvas's own pixels, kept on it. */
    float sx = (float)w / (float)outW, sy = (float)h / (float)outH;
    float x0 = SDL_clamp(rect->x * sx, 0.0f, (float)w);
    float y0 = SDL_clamp(rect->y * sy, 0.0f, (float)h);
    float x1 = SDL_clamp((rect->x + rect->w) * sx, 0.0f, (float)w);
    float y1 = SDL_clamp((rect->y + rect->h) * sy, 0.0f, (float)h);
    if (x1 > x0 && y1 > y0) {
      wgpuRenderPassEncoderSetViewport(rp, x0, y0, x1 - x0, y1 - y0, 0.0f, 1.0f);
      wgpuRenderPassEncoderDraw(rp, 3, 1, 0, 0);
    }
  } else {
    wgpuRenderPassEncoderDraw(rp, 3, 1, 0, 0);
  }
  wgpuRenderPassEncoderEnd(rp);
  wgpuRenderPassEncoderRelease(rp);
  WGPUCommandBuffer cmds = wgpuCommandEncoderFinish(enc, NULL);
  wgpuCommandEncoderRelease(enc);
  wgpuQueueSubmit(webGpuDeviceQueue(), 1, &cmds);
  wgpuCommandBufferRelease(cmds);
  wgpuBindGroupRelease(group);
  webGpuDeviceFrameEnd();
  return true;
}
