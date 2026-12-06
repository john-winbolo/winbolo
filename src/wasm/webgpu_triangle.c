/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_triangle
 * Filename:      webgpu_triangle.c
 * Purpose:
 *   The WebGPU test triangle under the web client's 2D
 *   picture (webgpu_triangle.h).
 *
 *   Page layout. SDL's window fills the page
 *   (SDL_SetWindowFillDocument): SDL moves every other child
 *   of <body> into a hidden element and makes its canvas a
 *   fixed child of <body> at the top left, sized to the
 *   browser window in CSS pixels. The triangle's canvas
 *   therefore goes on <html>, before <body>, where SDL never
 *   looks: fixed at the same place, so it is drawn first and
 *   SDL's canvas is drawn over it. It takes no pointer
 *   events, so the mouse and keyboard reach SDL's canvas as
 *   before. Each frame it is placed on SDL's canvas's box and
 *   its drawing buffer sized to that box times the display's
 *   pixel ratio.
 *
 *   SDL makes its WebGL context with alpha (SDL's default 8
 *   alpha bits) and premultiplied alpha, so a pixel the game
 *   leaves at alpha 0 shows the triangle's canvas through
 *   it. The canvas's own CSS background (black, shell.html)
 *   is taken off while the triangle shows.
 *********************************************************/

#include "webgpu_triangle.h"

#include <emscripten.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "webgpu_device.h"
#include "../gui/sdl3/dialogs/imgui_keysetup.h"
#include "../gui/sdl3/sdl3draw.h"

#define TRIANGLE_CANVAS_ID "wbgpu3d"

typedef enum {
  TRIANGLE_UNREAD = 0, /* the page's parameter not read yet */
  TRIANGLE_OFF,        /* no ?gpu0: nothing runs */
  TRIANGLE_ON          /* ?gpu0: F3 switches it */
} TriangleMode;

static TriangleMode s_mode = TRIANGLE_UNREAD;
static bool s_wanted;        /* switched on by F3 or ?gpu0=shown */
static bool s_canvasShown;   /* the canvas is on the page */
static bool s_failureSaid;   /* the reason it cannot show was given */

/* Where to centre the triangle this frame, in the 2D canvas's pixels, and
   that canvas's size; set by webGpuTriangleClearBehind. */
static bool s_holeSet;
static SDL_FRect s_hole;
static int s_holeOutW, s_holeOutH;

static WGPURenderPipeline s_pipeline;
static WGPUBuffer s_vertices;
static WGPUBuffer s_uniforms;
static WGPUBindGroup s_bindGroup;
static bool s_drawFailed;

/* The time the triangle's frames take on the page's thread, for the log. */
static double s_costMs;
static int s_costFrames;

/* The page's ?gpu0: 0 without it, 1 for the switch, 2 to start shown.
   shell.html reads it when the page loads, as the game replaces the
   address once it starts. */
EM_JS(int, webGpuTrianglePageSetting, (void), {
  var v = String((typeof Module !== "undefined" && Module.wbGpu0) || "");
  if (v.length === 0) return 0;
  return (v === "shown" || v === "2") ? 2 : 1;
});

/* Makes the canvas, hidden, on <html> before <body>. */
EM_JS(void, webGpuTriangleMakeCanvas, (void), {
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

/* Shows or hides the canvas, and takes the game canvas's CSS background
   off while it shows. */
EM_JS(void, webGpuTriangleShowCanvas, (int on), {
  var c = document.getElementById('wbgpu3d');
  var game = Module.canvas || document.getElementById('canvas');
  if (c) c.style.display = on ? 'block' : 'none';
  if (game) game.style.background = on ? "transparent" : "";
});

/* Puts the canvas on the game canvas's box and returns the drawing buffer
   size that box needs at the display's pixel ratio, width in the high 16
   bits and height in the low 16; 0 when there is no box, or the page is
   hidden and nothing drawn would be seen (its frames then come from a
   timer, not the display). */
EM_JS(int, webGpuTriangleFitCanvas, (void), {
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

static const char kTriangleWgsl[] =
    "struct Place {\n"
    "  centreScale : vec4f,\n" /* centre x, y and scale x, y in clip space */
    "  turn : vec4f,\n"        /* cos, sin of the angle */
    "};\n"
    "@group(0) @binding(0) var<uniform> place : Place;\n"
    "struct Out {\n"
    "  @builtin(position) pos : vec4f,\n"
    "  @location(0) colour : vec3f,\n"
    "};\n"
    "@vertex fn vs(@location(0) p : vec2f, @location(1) colour : vec3f) -> Out {\n"
    "  let c = place.turn.x;\n"
    "  let s = place.turn.y;\n"
    "  let q = vec2f(p.x * c - p.y * s, p.x * s + p.y * c);\n"
    "  var o : Out;\n"
    "  o.pos = vec4f(place.centreScale.xy + q * place.centreScale.zw, 0.0, 1.0);\n"
    "  o.colour = colour;\n"
    "  return o;\n"
    "}\n"
    "@fragment fn fs(i : Out) -> @location(0) vec4f {\n"
    "  return vec4f(i.colour, 1.0);\n"
    "}\n";

/* Corners on the unit circle, a red, a green and a blue one. */
static const float kTriangleVertices[3 * 5] = {
    0.0f,      1.0f, 1.0f, 0.15f, 0.15f,
    -0.8660f, -0.5f, 0.15f, 1.0f, 0.15f,
    0.8660f,  -0.5f, 0.2f, 0.35f, 1.0f,
};

static WGPUStringView sv(const char *s) {
  WGPUStringView v;
  v.data = s;
  v.length = WGPU_STRLEN;
  return v;
}

/* Makes the pipeline, the buffers and the bind group. False if any could
   not be made. */
static bool makeDrawing(WGPUDevice device) {
  WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
  WGPUShaderModuleDescriptor moduleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  WGPUShaderModule module;
  WGPUBufferDescriptor bufDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
  WGPUVertexAttribute attrs[2] = {WGPU_VERTEX_ATTRIBUTE_INIT,
                                  WGPU_VERTEX_ATTRIBUTE_INIT};
  WGPUVertexBufferLayout layout = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
  WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
  WGPURenderPipelineDescriptor pipeDesc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  WGPUBindGroupLayout groupLayout;
  WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
  WGPUBindGroupDescriptor groupDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;

  wgsl.code = sv(kTriangleWgsl);
  moduleDesc.nextInChain = &wgsl.chain;
  moduleDesc.label = sv("triangle shader");
  module = wgpuDeviceCreateShaderModule(device, &moduleDesc);
  if (module == NULL) return false;

  attrs[0].format = WGPUVertexFormat_Float32x2;
  attrs[0].offset = 0;
  attrs[0].shaderLocation = 0;
  attrs[1].format = WGPUVertexFormat_Float32x3;
  attrs[1].offset = 2 * sizeof(float);
  attrs[1].shaderLocation = 1;
  layout.stepMode = WGPUVertexStepMode_Vertex;
  layout.arrayStride = 5 * sizeof(float);
  layout.attributeCount = 2;
  layout.attributes = attrs;

  target.format = webGpuDeviceSurfaceFormat();
  target.writeMask = WGPUColorWriteMask_All;
  fragment.module = module;
  fragment.entryPoint = sv("fs");
  fragment.targetCount = 1;
  fragment.targets = &target;

  pipeDesc.label = sv("triangle");
  pipeDesc.layout = NULL; /* made from the shader */
  pipeDesc.vertex.module = module;
  pipeDesc.vertex.entryPoint = sv("vs");
  pipeDesc.vertex.bufferCount = 1;
  pipeDesc.vertex.buffers = &layout;
  pipeDesc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
  pipeDesc.primitive.cullMode = WGPUCullMode_None;
  pipeDesc.multisample.count = 1;
  pipeDesc.multisample.mask = 0xFFFFFFFFu;
  pipeDesc.fragment = &fragment;
  s_pipeline = wgpuDeviceCreateRenderPipeline(device, &pipeDesc);
  wgpuShaderModuleRelease(module);
  if (s_pipeline == NULL) return false;

  bufDesc.label = sv("triangle vertices");
  bufDesc.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
  bufDesc.size = sizeof kTriangleVertices;
  s_vertices = wgpuDeviceCreateBuffer(device, &bufDesc);
  bufDesc.label = sv("triangle place");
  bufDesc.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
  bufDesc.size = 8 * sizeof(float);
  s_uniforms = wgpuDeviceCreateBuffer(device, &bufDesc);
  if (s_vertices == NULL || s_uniforms == NULL) return false;
  wgpuQueueWriteBuffer(webGpuDeviceQueue(), s_vertices, 0, kTriangleVertices,
                       sizeof kTriangleVertices);

  groupLayout = wgpuRenderPipelineGetBindGroupLayout(s_pipeline, 0);
  entry.binding = 0;
  entry.buffer = s_uniforms;
  entry.offset = 0;
  entry.size = 8 * sizeof(float);
  groupDesc.layout = groupLayout;
  groupDesc.entryCount = 1;
  groupDesc.entries = &entry;
  s_bindGroup = wgpuDeviceCreateBindGroup(device, &groupDesc);
  wgpuBindGroupLayoutRelease(groupLayout);
  return s_bindGroup != NULL;
}

/* Draws one frame at w x h device pixels. */
static void drawTriangle(int w, int h) {
  WGPUDevice device = webGpuDeviceGet();
  WGPUTextureView view;
  WGPUCommandEncoder enc;
  WGPURenderPassColorAttachment colour = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  WGPURenderPassDescriptor passDesc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  WGPURenderPassEncoder pass;
  WGPUCommandBuffer cmds;
  float place[8];
  float cx = 0.0f, cy = 0.0f, radiusX, radiusY;
  double angle;

  if (device == NULL || s_drawFailed) return;
  if (s_pipeline == NULL && !makeDrawing(device)) {
    s_drawFailed = true;
    printf("[webgpu] could not make the triangle's pipeline or buffers\n");
    return;
  }

  /* Centred on the hole the 2D picture left this frame, or on the whole
     canvas; its radius 40% of the hole's shorter side. */
  if (s_holeSet && s_holeOutW > 0 && s_holeOutH > 0) {
    float side = s_hole.w < s_hole.h ? s_hole.w : s_hole.h;
    cx = ((s_hole.x + s_hole.w * 0.5f) / (float)s_holeOutW) * 2.0f - 1.0f;
    cy = 1.0f - ((s_hole.y + s_hole.h * 0.5f) / (float)s_holeOutH) * 2.0f;
    radiusX = 0.8f * side / (float)s_holeOutW;
    radiusY = 0.8f * side / (float)s_holeOutH;
  } else {
    float side = (float)(w < h ? w : h);
    radiusX = 0.8f * side / (float)w;
    radiusY = 0.8f * side / (float)h;
  }
  /* A turn every 12 seconds. */
  angle = fmod(emscripten_get_now() / 1000.0, 12.0) * (2.0 * M_PI / 12.0);
  place[0] = cx;
  place[1] = cy;
  place[2] = radiusX;
  place[3] = radiusY;
  place[4] = (float)cos(angle);
  place[5] = (float)sin(angle);
  place[6] = 0.0f;
  place[7] = 0.0f;

  view = webGpuDeviceFrameBegin(w, h);
  if (view == NULL) return;
  wgpuQueueWriteBuffer(webGpuDeviceQueue(), s_uniforms, 0, place, sizeof place);

  colour.view = view;
  colour.loadOp = WGPULoadOp_Clear;
  colour.storeOp = WGPUStoreOp_Store;
  colour.clearValue.r = 0.05;
  colour.clearValue.g = 0.08;
  colour.clearValue.b = 0.16;
  colour.clearValue.a = 1.0;
  passDesc.colorAttachmentCount = 1;
  passDesc.colorAttachments = &colour;

  enc = wgpuDeviceCreateCommandEncoder(device, NULL);
  pass = wgpuCommandEncoderBeginRenderPass(enc, &passDesc);
  wgpuRenderPassEncoderSetPipeline(pass, s_pipeline);
  wgpuRenderPassEncoderSetBindGroup(pass, 0, s_bindGroup, 0, NULL);
  wgpuRenderPassEncoderSetVertexBuffer(pass, 0, s_vertices, 0,
                                       sizeof kTriangleVertices);
  wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  cmds = wgpuCommandEncoderFinish(enc, NULL);
  wgpuCommandEncoderRelease(enc);
  wgpuQueueSubmit(webGpuDeviceQueue(), 1, &cmds);
  wgpuCommandBufferRelease(cmds);
  webGpuDeviceFrameEnd();
}

/* The switch: a press of F3, the 3D view's key on the desktop, on any
   screen, unless a text field has the keyboard or Key Setup is waiting
   for a key. Runs as SDL queues the event, so every screen's own loop
   sees the same switch. */
static bool SDLCALL onEvent(void *userdata, SDL_Event *ev) {
  SDL_Window *window = sdl3DrawGetWindow();
  (void)userdata;
  if (ev->type != SDL_EVENT_KEY_DOWN || ev->key.repeat ||
      ev->key.scancode != SDL_SCANCODE_F3) {
    return true;
  }
  if (window != NULL && SDL_TextInputActive(window)) return true;
  if (imguiKeySetupIsCapturingInGameKey()) return true;
  s_wanted = !s_wanted;
  printf("[webgpu] F3: triangle %s\n", s_wanted ? "on" : "off");
  return true;
}

static void readPageSetting(void) {
  int setting = webGpuTrianglePageSetting();
  SDL_Renderer *r = sdl3DrawGetRenderer();
  if (setting == 0) {
    s_mode = TRIANGLE_OFF;
    return;
  }
  s_mode = TRIANGLE_ON;
  s_wanted = (setting == 2);
  webGpuTriangleMakeCanvas();
  SDL_AddEventWatch(onEvent, NULL);
  printf("[webgpu] triangle test on (F3 switches it, %s now); 2D renderer %s\n",
         s_wanted ? "shown" : "hidden", r ? SDL_GetRendererName(r) : "none");
}

bool webGpuTriangleShowing(void) {
  return s_mode == TRIANGLE_ON && s_wanted &&
         webGpuDeviceState() == WEBGPU_DEVICE_READY && !s_drawFailed;
}

void webGpuTriangleClearBehind(SDL_Renderer *renderer, const SDL_FRect *rect) {
  SDL_BlendMode mode = SDL_BLENDMODE_NONE;
  Uint8 r = 0, g = 0, b = 0, a = 0;
  int outW = 0, outH = 0;

  if (renderer == NULL || !webGpuTriangleShowing()) return;
  SDL_GetRenderDrawBlendMode(renderer, &mode);
  SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
  SDL_RenderFillRect(renderer, rect);
  SDL_SetRenderDrawColor(renderer, r, g, b, a);
  SDL_SetRenderDrawBlendMode(renderer, mode);

  SDL_GetCurrentRenderOutputSize(renderer, &outW, &outH);
  if (rect != NULL) {
    s_hole = *rect;
  } else {
    s_hole.x = 0.0f;
    s_hole.y = 0.0f;
    s_hole.w = (float)outW;
    s_hole.h = (float)outH;
  }
  s_holeOutW = outW;
  s_holeOutH = outH;
  s_holeSet = true;
}

void webGpuTriangleFrame(void) {
  bool show;
  double start;

  if (s_mode == TRIANGLE_UNREAD) readPageSetting();
  if (s_mode != TRIANGLE_ON) return;

  start = emscripten_get_now();
  if (s_wanted && webGpuDeviceState() == WEBGPU_DEVICE_NONE) {
    webGpuDeviceRequest("#" TRIANGLE_CANVAS_ID);
  }
  if ((webGpuDeviceState() == WEBGPU_DEVICE_FAILED || s_drawFailed) &&
      !s_failureSaid) {
    s_failureSaid = true;
    printf("[webgpu] no WebGPU picture, carrying on in 2D: %s\n",
           s_drawFailed ? "the triangle could not be made"
                        : webGpuDeviceFailure());
  }

  show = webGpuTriangleShowing();
  if (show != s_canvasShown) {
    webGpuTriangleShowCanvas(show ? 1 : 0);
    s_canvasShown = show;
    printf("[webgpu] triangle canvas %s\n", show ? "shown" : "hidden");
  }
  if (show) {
    int packed = webGpuTriangleFitCanvas();
    if (packed != 0) drawTriangle((packed >> 16) & 0xFFFF, packed & 0xFFFF);
    s_costMs += emscripten_get_now() - start;
    if (++s_costFrames == 600) {
      printf("[webgpu] triangle: %.3f ms a frame on the page's thread "
             "(average of %d)\n", s_costMs / s_costFrames, s_costFrames);
      s_costMs = 0.0;
      s_costFrames = 0;
    }
  }
  s_holeSet = false;
}
