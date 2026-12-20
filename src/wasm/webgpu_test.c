/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_test
 * Filename:      webgpu_test.c
 * Purpose:
 *   Runs the SDL GPU test scenes (tests/sdl_gpu_web/gputest.h)
 *   on the web through sdl_gpu_web.c, for a page opened with
 *   ?gpu1=<what>:
 *     <scene>       draws the scene every frame on the
 *                   page's WebGPU canvas
 *     all           sends every scene's first frame to the
 *                   test server (/__gpu1/shot), one by one
 *     frames:<scene>:<n>  sends frames 0..n-1 of the scene
 *     cost          2,000 draws a frame, each pushing vertex
 *                   and fragment uniforms, for 1,000 frames:
 *                   time a frame and memory, sent as log lines
 *     idle          as cost, drawing nothing: the game's own
 *                   memory over the same frames
 *     pipelines     the time to make a pipeline
 *     lost          destroys the device after a few frames and
 *                   checks later calls fail cleanly
 *     resize        the resize scene with the page canvas
 *                   resized every frame for five seconds
 *     errors        calls that must fail, and how
 *   Results go to the console and, as lines, to /__gpu1/log;
 *   the end to /__gpu1/done. A page served without the test
 *   server only logs to the console.
 *********************************************************/

#include "webgpu_test.h"

#include <SDL3/SDL.h>
#include <emscripten.h>
#include <malloc.h>
#include <stdio.h>

#include "gputest.h"
#include "sdl_gpu_web_internal.h"
#include "webgpu_device.h"
#include "webgpu_page.h"

EM_JS(int, webGpuTestSettingJs, (char *out, int size), {
  var v = String((typeof Module !== "undefined" && Module.wbGpu1) || "");
  stringToUTF8(v, out, size);
  return v.length;
});

EM_JS(void, webGpuTestPostJs, (const char *path, const void *data, int size), {
  var body = data ? HEAPU8.slice(data, data + size) : "";
  fetch(UTF8ToString(path), {method: "POST", body: body}).catch(function() {});
});

EM_JS(double, webGpuTestHeapJs, (int which), {
  if (which == 0) return HEAPU8.length;
  return (performance && performance.memory) ? performance.memory.usedJSHeapSize : -1;
});

/* Resizes SDL's canvas box (and so the page canvas, which follows it). */
EM_JS(void, webGpuTestCanvasSizeJs, (int w, int h), {
  var game = Module.canvas || document.getElementById('canvas');
  if (!game) return;
  if (w <= 0) {
    game.style.width = "";
    game.style.height = "";
  } else {
    game.style.width = w + "px";
    game.style.height = h + "px";
  }
});

typedef enum {
  MODE_OFF,
  MODE_UNREAD,
  MODE_SHOW,
  MODE_ALL,
  MODE_FRAMES,
  MODE_COST,
  MODE_PIPELINES,
  MODE_LOST,
  MODE_RESIZE,
  MODE_ERRORS
} Mode;

static Mode s_mode = MODE_UNREAD;
static char s_setting[96];
static int s_scene;
static int s_frames;
static SDL_GPUDevice *s_device;
static GpuTest *s_test;
static bool s_failed, s_done, s_shown;
static int s_frame;
static int s_step;
static SDL_GPUFence *s_fence;
static double s_startMs, s_lastMs;
static double s_costCpu, s_costGap, s_costMax;
static int s_costFrames;

static void say(const char *fmt, ...) {
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  SDL_vsnprintf(line, sizeof line - 1, fmt, ap);
  va_end(ap);
  printf("[gpu1] %s\n", line);
  SDL_strlcat(line, "\n", sizeof line);
  webGpuTestPostJs("/__gpu1/log", line, (int)SDL_strlen(line));
}

static void finish(const char *how) {
  char body[256];
  s_done = true;
  SDL_snprintf(body, sizeof body, "{\"result\": \"%s\"}", how);
  say("done: %s", how);
  webGpuTestPostJs("/__gpu1/done", body, (int)SDL_strlen(body));
}

static void fail(const char *what) {
  s_failed = true;
  say("FAILED %s: %s", what, SDL_GetError());
  finish("failed");
}

static void readSetting(void) {
  webGpuTestSettingJs(s_setting, sizeof s_setting);
  if (s_setting[0] == '\0') {
    s_mode = MODE_OFF;
    return;
  }
  s_scene = gpuTestSceneFind(s_setting);
  if (SDL_strcmp(s_setting, "all") == 0) {
    s_mode = MODE_ALL;
  } else if (SDL_strncmp(s_setting, "frames:", 7) == 0) {
    char name[64];
    const char *colon = SDL_strchr(s_setting + 7, ':');
    size_t n = colon ? (size_t)(colon - (s_setting + 7)) : SDL_strlen(s_setting + 7);
    SDL_strlcpy(name, s_setting + 7, SDL_min(n + 1, sizeof name));
    s_scene = gpuTestSceneFind(name);
    s_frames = colon ? SDL_atoi(colon + 1) : 30;
    s_mode = s_scene >= 0 ? MODE_FRAMES : MODE_OFF;
  } else if (SDL_strcmp(s_setting, "cost") == 0 || SDL_strcmp(s_setting, "idle") == 0) {
    s_mode = MODE_COST;
    s_scene = gpuTestSceneFind("draws2000");
  } else if (SDL_strcmp(s_setting, "pipelines") == 0) {
    s_mode = MODE_PIPELINES;
    s_scene = gpuTestSceneFind("mesh");
  } else if (SDL_strcmp(s_setting, "lost") == 0) {
    s_mode = MODE_LOST;
    s_scene = gpuTestSceneFind("mesh");
  } else if (SDL_strcmp(s_setting, "errors") == 0) {
    s_mode = MODE_ERRORS;
    s_scene = gpuTestSceneFind("mesh");
  } else if (SDL_strcmp(s_setting, "resize") == 0) {
    s_mode = MODE_RESIZE;
    s_scene = gpuTestSceneFind("resize");
  } else if (s_scene >= 0) {
    s_mode = MODE_SHOW;
  } else {
    s_mode = MODE_OFF;
    printf("[gpu1] no test called %s\n", s_setting);
    return;
  }
  say("test %s", s_setting);
  webGpuPageRequestDevice();
}

bool webGpuTestShowing(void) { return s_shown; }

/* Makes the SDL device and the scenes, once the browser has a device. */
static bool ready(void) {
  if (s_test != NULL) return true;
  if (!webGpuPageDeviceReady()) {
    const char *why = NULL;
    if (webGpuPageDeviceFailed(&why)) {
      SDL_SetError("%s", why);
      fail("device");
    }
    return false;
  }
  s_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_WGSL, true, NULL);
  if (s_device == NULL) {
    fail("SDL_CreateGPUDevice");
    return false;
  }
  say("device: %s on %s", SDL_GetGPUDeviceDriver(s_device),
      SDL_GetStringProperty(SDL_GetGPUDeviceProperties(s_device),
                            SDL_PROP_GPU_DEVICE_NAME_STRING, "?"));
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s_device);
  double t0 = emscripten_get_now();
  s_test = gpuTestCreate(s_device, cmd);
  if (s_test == NULL) {
    if (cmd) SDL_CancelGPUCommandBuffer(cmd);
    fail("gpuTestCreate");
    return false;
  }
  if (!SDL_SubmitGPUCommandBuffer(cmd)) {
    fail("upload submit");
    return false;
  }
  say("scenes made in %.1f ms", emscripten_get_now() - t0);
  s_startMs = emscripten_get_now();
  return true;
}

static void show(SDL_GPUTexture *pic) {
  if (!s_shown) {
    webGpuPageShowCanvas(true);
    s_shown = true;
  }
  webGpuPageShowTexture(s_device, pic);
}

/* Draws a frame of the scene and shows it; with download, also asks for
   its pixels (s_fence passes when they are in). */
static bool drawFrame(int scene, int frame, bool download) {
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s_device);
  if (cmd == NULL) return false;
  SDL_GPUTexture *pic = gpuTestDraw(s_test, scene, frame, cmd);
  if (pic == NULL) {
    SDL_CancelGPUCommandBuffer(cmd);
    return false;
  }
  if (download) {
    gpuTestDownload(s_test, cmd);
    s_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (s_fence == NULL) return false;
  } else if (!SDL_SubmitGPUCommandBuffer(cmd)) {
    return false;
  }
  show(pic);
  return true;
}

/* True once the asked-for pixels are in and sent as name. */
static bool sendWhenIn(const char *name) {
  if (s_fence == NULL || !SDL_QueryGPUFence(s_device, s_fence)) return false;
  SDL_ReleaseGPUFence(s_device, s_fence);
  s_fence = NULL;
  const Uint8 *px = gpuTestPixels(s_test);
  char path[160];
  SDL_snprintf(path, sizeof path, "/__gpu1/shot?name=%s&w=%d&h=%d", name, GPUTEST_WIDTH,
               GPUTEST_HEIGHT);
  if (px != NULL) webGpuTestPostJs(path, px, GPUTEST_WIDTH * GPUTEST_HEIGHT * 4);
  say("sent %s", name);
  return true;
}

static void runAll(void) {
  /* s_step: scene; a fence out means its pixels are on their way. */
  if (s_fence != NULL) {
    if (sendWhenIn(gpuTestSceneName(s_step))) s_step++;
    return;
  }
  if (s_step >= gpuTestSceneCount()) {
    finish("ok");
    return;
  }
  if (!drawFrame(s_step, 0, true)) fail(gpuTestSceneName(s_step));
}

static void runFrames(void) {
  char name[80];
  SDL_snprintf(name, sizeof name, "%s-%03d", gpuTestSceneName(s_scene), s_step);
  if (s_fence != NULL) {
    if (sendWhenIn(name)) s_step++;
    return;
  }
  if (s_step >= s_frames) {
    finish("ok");
    return;
  }
  if (!drawFrame(s_scene, s_step, true)) fail(name);
}

static void runCost(void) {
  double now = emscripten_get_now();
  if (s_frame > 0 && s_frame <= 1000) {
    double gap = now - s_lastMs;
    s_costGap += gap;
    if (gap > s_costMax) s_costMax = gap;
  }
  s_lastMs = now;
  if (s_frame == 1 || s_frame == 100 || s_frame == 500 || s_frame == 1000) {
    struct mallinfo mi = mallinfo();
    int blocks = 0, groups = 0, cmds = 0;
    webSdlGpuCounts(s_device, &blocks, &groups, &cmds);
    say("frame %d: malloc in use %d bytes, wasm heap %.0f bytes, JS heap %.0f bytes; "
        "uniform blocks made %d, bind groups cached %d, command buffers made %d",
        s_frame, mi.uordblks, webGpuTestHeapJs(0), webGpuTestHeapJs(1), blocks, groups, cmds);
  }
  if (s_frame == 1000) {
    say("cost: %d draws a frame, each pushing vertex and fragment uniforms: "
        "recording and submitting %.3f ms a frame, frame to frame %.3f ms "
        "(longest %.1f ms), over %d frames",
        gpuTestDrawCount(s_test), s_costCpu / s_costFrames, s_costGap / 1000.0, s_costMax,
        s_costFrames);
    finish("ok");
    return;
  }
  double t0 = emscripten_get_now();
  if (s_setting[0] == 'c' && !drawFrame(s_scene, s_frame, false)) {
    fail("cost frame");
    return;
  }
  s_costCpu += emscripten_get_now() - t0;
  s_costFrames++;
  s_frame++;
}

static void runPipelines(void) {
  /* Pipelines are made as the 3D view makes its own: one shader pair, a
     new pipeline each time. Timed to the return of the call, then to the
     first draw with it done. */
  if (s_step == 0) {
    drawFrame(s_scene, 0, false);
    s_step = 1;
    return;
  }
  if (s_step == 1) {
    double total = 0.0, longest = 0.0;
    const int n = 20;
    for (int i = 0; i < n; i++) {
      double t0 = emscripten_get_now();
      SDL_GPUGraphicsPipeline *p = gpuTestMakePipeline(s_test, i);
      double ms = emscripten_get_now() - t0;
      total += ms;
      if (ms > longest) longest = ms;
      if (p == NULL) {
        fail("pipeline");
        return;
      }
      SDL_ReleaseGPUGraphicsPipeline(s_device, p);
    }
    say("pipelines: %.3f ms a pipeline to return (longest %.3f ms) over %d", total / n,
        longest, n);
    s_startMs = emscripten_get_now();
    SDL_GPUGraphicsPipeline *p = gpuTestMakePipeline(s_test, 99);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s_device);
    gpuTestDrawWith(s_test, cmd, p);
    s_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    SDL_ReleaseGPUGraphicsPipeline(s_device, p);
    s_step = 2;
    return;
  }
  if (s_fence != NULL && SDL_QueryGPUFence(s_device, s_fence)) {
    say("pipelines: a new pipeline's first draw done %.1f ms after it was asked for",
        emscripten_get_now() - s_startMs);
    SDL_ReleaseGPUFence(s_device, s_fence);
    s_fence = NULL;
    finish("ok");
  }
}

static void runLost(void) {
  if (s_frame < 5) {
    if (!drawFrame(s_scene, s_frame, false)) fail("frame before loss");
    s_frame++;
    return;
  }
  if (s_frame == 5) {
    say("destroying the WebGPU device");
    wgpuDeviceDestroy(webSdlGpuDeviceHandle(s_device));
    s_frame++;
    return;
  }
  /* Every call from here on must fail or do nothing, without a crash. */
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s_device);
  say("after loss, frame %d: device state %d; AcquireGPUCommandBuffer %s (%s)", s_frame,
      (int)webGpuDeviceState(), cmd ? "gave a command buffer" : "NULL", SDL_GetError());
  if (cmd != NULL) {
    SDL_GPUTexture *pic = gpuTestDraw(s_test, s_scene, s_frame, cmd);
    bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    say("  draw %s, submit %s (%s)", pic ? "recorded" : "refused", ok ? "true" : "false",
        SDL_GetError());
  }
  SDL_GPUTextureCreateInfo ti;
  SDL_zero(ti);
  ti.type = SDL_GPU_TEXTURETYPE_2D;
  ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  ti.width = ti.height = 16;
  ti.layer_count_or_depth = ti.num_levels = 1;
  SDL_GPUTexture *tex = SDL_CreateGPUTexture(s_device, &ti);
  say("  CreateGPUTexture %s (%s); WaitForGPUIdle %s; show %s", tex ? "gave a texture" : "NULL",
      SDL_GetError(), SDL_WaitForGPUIdle(s_device) ? "true" : "false",
      webGpuPageShowTexture(s_device, NULL) ? "drew" : "refused");
  if (tex) SDL_ReleaseGPUTexture(s_device, tex);
  if (++s_frame >= 10) {
    gpuTestDestroy(s_test);
    SDL_DestroyGPUDevice(s_device);
    s_test = NULL;
    s_device = NULL;
    say("released everything after the loss");
    finish("ok");
  }
}

static void runResize(void) {
  double elapsed = emscripten_get_now() - s_startMs;
  if (elapsed > 5000.0) {
    webGpuTestCanvasSizeJs(0, 0);
    say("resize: %d frames over %.0f ms with the canvas a new size each frame, "
        "wasm heap %.0f bytes, JS heap %.0f bytes",
        s_frame, elapsed, webGpuTestHeapJs(0), webGpuTestHeapJs(1));
    finish("ok");
    return;
  }
  webGpuTestCanvasSizeJs(400 + (s_frame * 37) % 600, 300 + (s_frame * 23) % 400);
  if (!drawFrame(s_scene, s_frame, false)) fail("resize frame");
  s_frame++;
}

static int s_wrong;

/* Logs whether a call that must fail did, with SDL's error. */
static void expectFail(const char *what, bool failed) {
  if (!failed) s_wrong++;
  say("%s %s: %s", failed ? "fails as it should:" : "WRONG, did not fail:", what,
      failed ? SDL_GetError() : "");
}

static SDL_GPUShader *wgslShader(const char *code, SDL_GPUShaderStage stage, Uint32 samplers) {
  SDL_GPUShaderCreateInfo info;
  SDL_zero(info);
  info.code = (const Uint8 *)code;
  info.code_size = SDL_strlen(code);
  info.entrypoint = "main";
  info.format = SDL_GPU_SHADERFORMAT_WGSL;
  info.stage = stage;
  info.num_samplers = samplers;
  return SDL_CreateGPUShader(s_device, &info);
}

static SDL_GPUShader *s_badShader, *s_goodVert;

static void runErrors(void) {
  if (s_step == 0) {
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = ti.height = 16;
    ti.layer_count_or_depth = ti.num_levels = 1;
    ti.format = SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM;
    expectFail("texture in ASTC", SDL_CreateGPUTexture(s_device, &ti) == NULL);
    ti.format = SDL_GPU_TEXTUREFORMAT_R16_UNORM;
    expectFail("texture in R16_UNORM", SDL_CreateGPUTexture(s_device, &ti) == NULL);
    ti.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    ti.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    expectFail("R32F as a depth target", SDL_CreateGPUTexture(s_device, &ti) == NULL);
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.width = 100000;
    expectFail("texture 100000 wide", SDL_CreateGPUTexture(s_device, &ti) == NULL);
    SDL_GPUBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bi.size = 0xF0000000u;
    expectFail("buffer of 3.75 GB", SDL_CreateGPUBuffer(s_device, &bi) == NULL);
    expectFail("sample count 8",
               !SDL_GPUTextureSupportsSampleCount(s_device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                                  SDL_GPU_SAMPLECOUNT_8));
    SDL_GPUShaderCreateInfo si;
    SDL_zero(si);
    si.code = (const Uint8 *)"\x03\x02\x23\x07";
    si.code_size = 4;
    si.entrypoint = "main";
    si.format = SDL_GPU_SHADERFORMAT_SPIRV;
    si.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    expectFail("SPIR-V shader", SDL_CreateGPUShader(s_device, &si) == NULL);
    expectFail("WGSL texture at an odd binding",
               wgslShader("@group(2) @binding(3) var t : texture_2d<f32>;\n"
                          "@fragment fn main() -> @location(0) vec4f { return vec4f(1.0); }\n",
                          SDL_GPU_SHADERSTAGE_FRAGMENT, 2) == NULL);
    expectFail("WGSL texture slot past num_samplers",
               wgslShader("@group(2) @binding(2) var t : texture_2d<f32>;\n"
                          "@fragment fn main() -> @location(0) vec4f { return vec4f(1.0); }\n",
                          SDL_GPU_SHADERSTAGE_FRAGMENT, 1) == NULL);
    /* WGSL that does not compile: WebGPU says so later, through an error
       scope, so the shader is made and the pipeline made from it once the
       report is in fails. */
    s_badShader = wgslShader("@fragment fn main() -> @location(0) vec4f { return nonsense; }\n",
                             SDL_GPU_SHADERSTAGE_FRAGMENT, 0);
    s_goodVert = wgslShader("@vertex fn main() -> @builtin(position) vec4f { return vec4f(0.0); }\n",
                            SDL_GPU_SHADERSTAGE_VERTEX, 0);
    say("shader that does not compile: made %s (WebGPU reports it later)",
        s_badShader ? "a handle" : "NULL");
    say("GetGPUShaderFormats %s WGSL; SupportsFormat RGBA16F target %d, D32F depth+sampler %d, "
        "R32F 4x %d, RGBA16F 4x %d",
        SDL_GetGPUShaderFormats(s_device) == SDL_GPU_SHADERFORMAT_WGSL ? "is" : "is NOT",
        SDL_GPUTextureSupportsFormat(s_device, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                     SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER),
        SDL_GPUTextureSupportsFormat(s_device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET |
                                         SDL_GPU_TEXTUREUSAGE_SAMPLER),
        SDL_GPUTextureSupportsSampleCount(s_device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT,
                                          SDL_GPU_SAMPLECOUNT_4),
        SDL_GPUTextureSupportsSampleCount(s_device, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                          SDL_GPU_SAMPLECOUNT_4));
    /* Four command buffers recorded at once, one of them cancelled with
       work in it, the others submitted in order. */
    SDL_GPUCommandBuffer *four[4];
    for (int i = 0; i < 4; i++) {
      four[i] = SDL_AcquireGPUCommandBuffer(s_device);
      gpuTestDraw(s_test, (s_scene + i) % gpuTestSceneCount(), i, four[i]);
    }
    bool cancelled = SDL_CancelGPUCommandBuffer(four[2]);
    bool submitted = SDL_SubmitGPUCommandBuffer(four[0]) && SDL_SubmitGPUCommandBuffer(four[1]) &&
                     SDL_SubmitGPUCommandBuffer(four[3]);
    say("four command buffers at once: cancel %s, submits %s", cancelled ? "true" : "false",
        submitted ? "true" : "false");
    if (!cancelled || !submitted) s_wrong++;
    /* A fence the GPU cannot have passed yet: the wait lets the browser
       run until it has. */
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s_device);
    gpuTestDraw(s_test, s_scene, 0, cmd);
    s_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    double waitStart = emscripten_get_now();
    bool waited = SDL_WaitForGPUFences(s_device, true, &s_fence, 1);
    say("waiting on a fresh fence: %s after %.1f ms%s", waited ? "passed" : "failed",
        emscripten_get_now() - waitStart, waited ? "" : SDL_GetError());
    if (!waited) s_wrong++;
    s_step = 1;
    s_frame = 0;
    return;
  }
  if (s_step == 1) {
    if (s_fence && SDL_QueryGPUFence(s_device, s_fence)) {
      say("the fence passed %d frame(s) later", s_frame);
      SDL_ReleaseGPUFence(s_device, s_fence);
      s_fence = NULL;
    }
    if (++s_frame < 10 || s_fence) return;
    SDL_GPUColorTargetDescription ct;
    SDL_zero(ct);
    ct.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUGraphicsPipelineCreateInfo pi;
    SDL_zero(pi);
    pi.vertex_shader = s_goodVert;
    pi.fragment_shader = s_badShader;
    pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.target_info.color_target_descriptions = &ct;
    pi.target_info.num_color_targets = 1;
    SDL_GPUGraphicsPipeline *p = s_badShader ? SDL_CreateGPUGraphicsPipeline(s_device, &pi) : NULL;
    expectFail("pipeline from the shader that did not compile", p == NULL);
    SDL_ReleaseGPUShader(s_device, s_badShader);
    SDL_ReleaseGPUShader(s_device, s_goodVert);
    say("errors: %d wrong", s_wrong);
    finish(s_wrong ? "failed" : "ok");
  }
}

void webGpuTestFrame(void) {
  if (s_mode == MODE_UNREAD) readSetting();
  if (s_mode == MODE_OFF || s_done || !ready()) return;
  switch (s_mode) {
  case MODE_SHOW:
    if (!drawFrame(s_scene, s_frame++, false)) fail("frame");
    break;
  case MODE_ALL: runAll(); break;
  case MODE_FRAMES: runFrames(); break;
  case MODE_COST: runCost(); break;
  case MODE_PIPELINES: runPipelines(); break;
  case MODE_LOST: runLost(); break;
  case MODE_RESIZE: runResize(); break;
  case MODE_ERRORS: runErrors(); break;
  default: break;
  }
}
