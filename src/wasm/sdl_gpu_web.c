/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          sdl_gpu_web
 * Filename:      sdl_gpu_web.c
 * Purpose:
 *   SDL's GPU functions on WebGPU (sdl_gpu_web.h). The
 *   functions below are written under SDL's names; the
 *   header turns each into WebSDL_<rest of the name>.
 *
 *   How SDL's model is kept on WebGPU:
 *
 *   Command buffers. An SDL command buffer records into a
 *   WebGPU command encoder. Uploads from transfer buffers
 *   are queue writes (wgpuQueueWriteBuffer and
 *   wgpuQueueWriteTexture) taken at submit, in their place
 *   among the recorded work: the encoder is finished where
 *   an upload comes, and at submit the pieces are handed to
 *   the queue in order, so every upload lands after the
 *   work recorded before it and before the work after it,
 *   as on SDL's own drivers. Queue order also stands in for
 *   SDL's cycling: a buffer or texture written again is
 *   never seen half-written by work already submitted, so
 *   the cycle flags are taken and need nothing more.
 *
 *   Transfer buffers. An upload transfer buffer is memory on
 *   this side; a map with cycling gives fresh memory when
 *   recorded uploads still want the old, and a map without
 *   it gives fresh memory holding the old contents. A
 *   download is a copy into a WebGPU buffer, mapped once
 *   the work is done (the browser answers between frames)
 *   and copied into the transfer buffer's memory; its fence
 *   is passed only then.
 *
 *   Uniforms. Pushed data stays in force for later draws in
 *   the command buffer until pushed again, as in SDL. At
 *   each draw whose data changed it is copied into a 1 MB
 *   block on this side, 256-byte aligned, and the draw
 *   binds the block's WebGPU buffer with dynamic offsets
 *   (four slots a stage, each a 32 KB window, as SDL's
 *   WebGPU driver has them). The blocks used are written to
 *   their buffers with one queue write each at submit.
 *
 *   Bind group layouts come from the shader's WGSL
 *   declarations, made when the shader is: a texture whose
 *   slot declares a sampler is a filterable float texture,
 *   one without (read with textureLoad) an unfilterable one,
 *   and a texture_depth_* a depth texture, whose sampler is
 *   a non-filtering one (or a comparison sampler where the
 *   WGSL says sampler_comparison). What is bound is fitted
 *   to that: a depth texture bound where a depth texture is
 *   declared is read as it is; one bound where a filterable
 *   float texture is declared is read through a float copy
 *   of it (its "mirror"), which is brought up to date at the
 *   end of every pass that draws into it; a colour texture
 *   bound where a depth texture is declared is replaced by a
 *   1x1 depth texture holding 1.0, and a filtering sampler
 *   bound for a depth texture by a nearest-pixel one.
 *
 *   Errors. Calls that SDL would refuse are refused here the
 *   same way: false or NULL, with SDL_GetError saying why.
 *   WebGPU reports a failed creation later, through error
 *   scopes; such an object is marked failed when the report
 *   comes, it is logged, and later calls that use it fail.
 *   Once the device is lost every call fails or does
 *   nothing.
 *
 *   Pipelines. Made as SDL makes them, at once, unless the
 *   device was made with the web's own property for it
 *   (sdl_gpu_web.h): then the browser builds
 *   each one on a thread of its own and the handle comes
 *   back at once, before the pipeline is there. A draw with
 *   a pipeline still on its way is left out, so the caller
 *   waits for webSdlGpuBackgroundPipelines to say none is
 *   (sdl_gpu_web_internal.h). Made at once, a pipeline of a
 *   large shader holds up the browser's GPU work for the
 *   whole page, the 2D canvas too, for as long as it takes.
 *   A second property of the web's own hands them over one
 *   at a time, for a browser that builds them all on the
 *   one thread its WebGL needs too. Each shader handed
 *   over and each pipeline asked for and come is a line on
 *   the console with the time, on such a device.
 *
 *   Waits (SDL_WaitForGPUFences, SDL_WaitForGPUIdle) let
 *   the browser run through Asyncify until the GPU's answer
 *   comes, as SDL's WebGPU driver waits.
 *
 *   SDL_CreateTextureWithProperties with a GPU texture gives
 *   a stand-in carrying it (sdl_gpu_web.h), as the web's 2D
 *   renderer cannot draw from one.
 *
 *   Not on the web: compute, storage textures and buffers,
 *   mipmap generation, blits and window swapchains. Those
 *   calls fail with a reason.
 *********************************************************/

#include "sdl_gpu_web.h"

#include <SDL3/SDL.h>
#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/html5.h>
#include <stdarg.h>
#include <stdio.h>
#include <webgpu/webgpu.h>

#include "sdl_gpu_web_internal.h"
#include "web_gpu_refusal.h"
#include "webgpu_device.h"

#define WEBSDL_SLOTS 16           /* texture-sampler slots a stage */
#define WEBSDL_UNIFORM_SLOTS 4    /* uniform slots a stage */
#define WEBSDL_UNIFORM_WINDOW 32768u
#define WEBSDL_UNIFORM_ALIGN 256u
#define WEBSDL_UNIFORM_BLOCK (1u << 20)
#define WEBSDL_GROUP_CACHE 1024   /* bind groups kept, a power of two */
#define WEBSDL_MAX_TARGETS 8
#define WEBSDL_VERTEX_BUFFERS 16 /* vertex buffer bindings, as SDL's own
                                   MAX_VERTEX_BUFFERS */

/* ------------------------------------------------------------------ */
/* Objects                                                              */
/* ------------------------------------------------------------------ */

/* What a shader's WGSL declares for one texture-sampler slot. */
typedef enum {
  SLOT_UNUSED = 0,
  SLOT_FLOAT,        /* texture_*<f32> with its sampler */
  SLOT_UNFILTERABLE, /* texture_*<f32> without a sampler */
  SLOT_DEPTH,        /* texture_depth_* */
  SLOT_SINT,
  SLOT_UINT
} SlotKind;

typedef struct SlotDecl {
  Uint8 kind;              /* SlotKind */
  Uint8 dimension;         /* WGPUTextureViewDimension */
  bool multisampled;
  bool sampler;            /* its sampler is declared */
  bool comparison;         /* ... as sampler_comparison */
} SlotDecl;

/* A creation's WebGPU error report, which may come after the object is
   gone: shared, and freed by whichever lets go last. */
typedef struct ErrorCell {
  int refs;
  bool failed;
  char what[48];
  char message[256]; /* WebGPU's report, once failed */
} ErrorCell;

typedef struct UniformBlock {
  WGPUBuffer buffer;
  WGPUBindGroup group[2]; /* vertex, fragment */
  Uint8 *staging;
  Uint32 used;
  struct UniformBlock *next;
} UniformBlock;

typedef struct CachedGroup {
  WGPUBindGroupLayout layout;
  Uint32 hash;
  Uint32 count;
  Uint64 keys[2 * WEBSDL_SLOTS];
  WGPUBindGroup group;
} CachedGroup;

struct SDL_GPUDevice {
  WGPUDevice device;
  WGPUQueue queue;
  bool lostSaid;
  SDL_PropertiesID props;
  bool debug;
  Uint64 nextSerial;

  WGPUBindGroupLayout emptyLayout;
  WGPUBindGroup emptyGroup;
  WGPUBindGroupLayout uniformLayout[2];
  UniformBlock *freeBlocks;
  int blocksMade;
  int commandBuffersMade;

  CachedGroup groups[WEBSDL_GROUP_CACHE];

  /* Stand-ins for what does not fit a slot, made on first use. */
  SDL_GPUTexture *standinDepth;   /* 1x1 depth, 1.0 */
  SDL_GPUTexture *standinColour;  /* 1x1 RGBA8, white */
  SDL_GPUSampler *standinSampler;
  WGPURenderPipeline mirrorPipeline;
  WGPUBindGroupLayout mirrorLayout;

  int openCommandBuffers;          /* acquired, not yet submitted */
  struct SDL_GPUTexture *destroyLater;
  struct SDL_GPUBuffer *destroyLaterBuffers;
  struct SDL_GPUSampler *destroyLaterSamplers;
  struct SDL_GPUGraphicsPipeline *destroyLaterPipelines;
  struct SDL_GPUCommandBuffer *freeCommandBuffers;
  /* Downloads whose buffers the browser has still to map: each points back
     at the device, which lets go of them all when it is destroyed. */
  struct Download *inFlight;
  int downloadsInFlight;
  bool float32Filterable;
  bool depthClipControl;
  bool compressionBC;
  bool rg11b10Renderable;
  bool pipelinesInBackground;
  bool pipelinesOneAtATime;
  WGPULimits limits;
  /* Work the browser turned away (web_gpu_refusal.h): once it has, no more
     is taken. NULL with no memory for it. */
  WebGpuRefusal *refusal;
};

struct SDL_GPUTexture {
  SDL_GPUDevice *device;
  WGPUTexture texture;
  WGPUTextureFormat format;
  SDL_GPUTextureCreateInfo info;
  Uint32 samples;
  Uint32 layers;           /* array layers (1 for 3D) */
  Uint64 serial;
  bool depth, stencil;
  ErrorCell *error;
  WGPUTextureView sampleViews[7]; /* by WGPUTextureViewDimension */
  WGPUTextureView *targetViews;   /* level * layers + layer, made on use */
  struct SDL_GPUTexture *mirror;  /* float copy of a depth texture */
  WGPUBindGroup mirrorGroup;
  bool mirrorWanted;
  bool everBound;
  struct SDL_GPUTexture *nextLater;
};

struct SDL_GPUSampler {
  SDL_GPUDevice *device;
  WGPUSampler sampler;
  Uint64 serial;
  bool comparison;
  bool filtering;  /* a linear filter or mip filter: not for a depth texture */
  struct SDL_GPUSampler *nextLater;
};

struct SDL_GPUBuffer {
  SDL_GPUDevice *device;
  WGPUBuffer buffer;
  Uint32 size;
  ErrorCell *error;
  struct SDL_GPUBuffer *nextLater;
};

typedef struct TransferBlock {
  Uint8 *data;
  int pending;       /* recorded uploads or downloads still using it */
  bool orphan;       /* its transfer buffer is released */
  struct SDL_GPUTransferBuffer *owner;
  struct TransferBlock *next;
} TransferBlock;

struct SDL_GPUTransferBuffer {
  SDL_GPUDevice *device;
  SDL_GPUTransferBufferUsage usage;
  Uint32 size;
  TransferBlock *current;
  TransferBlock *blocks; /* every block, current among them */
};

struct SDL_GPUShader {
  SDL_GPUDevice *device;
  WGPUShaderModule module;
  char *entry;
  SDL_GPUShaderStage stage;
  Uint32 numSamplers;
  Uint32 numUniforms;
  SlotDecl slots[WEBSDL_SLOTS];
  WGPUBindGroupLayout layout; /* NULL: no textures */
  ErrorCell *error;
};

struct SDL_GPUGraphicsPipeline {
  SDL_GPUDevice *device;
  WGPURenderPipeline pipeline; /* NULL while made in the background */
  SlotDecl slots[2][WEBSDL_SLOTS];
  WGPUBindGroupLayout layout[2];
  Uint32 numColorTargets;
  ErrorCell *error;
  bool waiting;   /* being made in the background */
  bool released;  /* released while waiting: freed when it comes */
  double askedAt; /* page time it was handed to the browser, ms */
  int number;     /* in the order asked for, from 1 */
  bool oneAtATime; /* handed over one at a time */
  struct PipelineAsk *ask;               /* kept until handed over */
  struct SDL_GPUGraphicsPipeline *later; /* the next kept one */
  struct SDL_GPUGraphicsPipeline *nextLater; /* released while recording */
};

/* A pipeline's description kept until it is handed to the browser
   (WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_ONE_AT_A_TIME_BOOLEAN), holding
   everything it points to. */
typedef struct PipelineAsk {
  WGPUDevice device;
  WGPURenderPipelineDescriptor desc;
  WGPUVertexBufferLayout buffers[8];
  WGPUVertexAttribute attrs[16];
  WGPUColorTargetState targets[WEBSDL_MAX_TARGETS];
  WGPUBlendState blends[WEBSDL_MAX_TARGETS];
  WGPUFragmentState fragment;
  WGPUDepthStencilState depth;
  char *vertexEntry, *fragmentEntry, *label;
} PipelineAsk;

/* The pipelines made in the background on every device, for
   webSdlGpuBackgroundPipelines. */
static WebSdlGpuBackground s_background;

struct SDL_GPUComputePipeline {
  int unused;
};

struct SDL_GPUFence {
  int userRefs;     /* 1 while the caller holds it */
  int outstanding;  /* answers the browser still owes */
  bool failed;      /* the work, or a download, failed: waiting says so */
  char why[160];    /* WebGPU's report, once failed */
};

/* OP_MIRROR: a depth texture no shader had read when a pass drew into it;
   at submit its float copy is brought up to date there if a shader has
   since read it as a float texture (mirrorLater). */
typedef enum { OP_ENCODED, OP_WRITE_BUFFER, OP_WRITE_TEXTURE, OP_MIRROR } OpKind;

typedef struct Op {
  OpKind kind;
  WGPUCommandBuffer commands;
  WGPUBuffer buffer;
  Uint64 offset;
  WGPUTexelCopyTextureInfo dst;
  WGPUTexelCopyBufferLayout layout;
  WGPUExtent3D extent;
  TransferBlock *block;
  Uint32 srcOffset;
  Uint32 size;
  struct SDL_GPUTexture *mirrorOf; /* OP_MIRROR */
} Op;

typedef struct Download {
  WGPUBuffer readback;
  Uint64 readbackSize;
  TransferBlock *block;
  Uint32 dstOffset;
  Uint32 rowBytes;     /* bytes of a row as the transfer buffer holds it */
  Uint32 paddedRow;    /* the same in the WebGPU buffer */
  Uint32 dstRowPitch;  /* bytes from row to row in the transfer buffer */
  Uint32 rows;         /* per layer */
  Uint32 layers;
  Uint32 dstLayerPitch;
  SDL_GPUDevice *device; /* NULL once the device is destroyed */
  SDL_GPUFence *fence;
  struct Download *prevInFlight, *nextInFlight;
} Download;

typedef struct UniformSlot {
  Uint8 *data;
  Uint32 size, capacity;
  Uint32 offset;
  bool dirty;
} UniformSlot;

typedef struct StageBinds {
  SDL_GPUTexture *textures[WEBSDL_SLOTS];
  SDL_GPUSampler *samplers[WEBSDL_SLOTS];
  bool dirty;
  WGPUBindGroup current;
} StageBinds;

struct SDL_GPURenderPass {
  SDL_GPUCommandBuffer *cmd;
};

struct SDL_GPUCopyPass {
  SDL_GPUCommandBuffer *cmd;
};

struct SDL_GPUComputePass {
  int unused;
};

struct SDL_GPUCommandBuffer {
  SDL_GPUDevice *device;
  WGPUCommandEncoder encoder;
  bool encoderUsed;
  Op *ops;
  int numOps, capOps;
  Download *downloads;
  int numDownloads, capDownloads;
  UniformSlot uniforms[2][WEBSDL_UNIFORM_SLOTS];
  bool uniformsDirty[2];
  UniformBlock *block;      /* the block draws now write into */
  UniformBlock *usedBlocks; /* every block this buffer wrote */

  struct SDL_GPURenderPass renderPassHandle;
  struct SDL_GPUCopyPass copyPassHandle;
  WGPURenderPassEncoder pass;
  bool inCopyPass;
  SDL_GPUGraphicsPipeline *pipeline;
  StageBinds binds[2];
  SDL_GPUTexture *passDepth;      /* to bring its mirror up to date */
  bool passDepthStored;
  bool failed;
  struct SDL_GPUCommandBuffer *nextFree;
};

/* ------------------------------------------------------------------ */
/* Small helpers                                                        */
/* ------------------------------------------------------------------ */

static WGPUStringView sv(const char *s) {
  WGPUStringView v;
  v.data = s;
  v.length = s != NULL ? WGPU_STRLEN : 0;
  return v;
}

static Uint32 alignUp(Uint32 v, Uint32 a) { return (v + a - 1u) & ~(a - 1u); }

/* True once the device is lost; says so once. */
static bool deviceLost(SDL_GPUDevice *device) {
  if (device == NULL) return true;
  if (webGpuDeviceState() == WEBGPU_DEVICE_READY) return false;
  if (!device->lostSaid) {
    device->lostSaid = true;
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "sdl_gpu_web: the WebGPU device is lost: %s",
                 webGpuDeviceFailure());
  }
  return true;
}

static bool failLost(void) {
  return SDL_SetError("The WebGPU device is lost: %s", webGpuDeviceFailure());
}

/* The browser turned away work handed to it, so no more is taken. */
static bool failRefused(SDL_GPUDevice *device) {
  return SDL_SetError("The browser turned away work handed to the WebGPU "
                      "device: %s",
                      webGpuRefusalWhy(device->refusal));
}

static ErrorCell *cellNew(const char *what) {
  ErrorCell *c = SDL_calloc(1, sizeof *c);
  if (c == NULL) return NULL;
  c->refs = 1;
  SDL_strlcpy(c->what, what, sizeof c->what);
  return c;
}

static void cellDrop(ErrorCell *c) {
  if (c != NULL && --c->refs == 0) SDL_free(c);
}

static void onScopePopped(WGPUPopErrorScopeStatus status, WGPUErrorType type,
                          WGPUStringView message, void *u1, void *u2) {
  ErrorCell *c = u1;
  (void)u2;
  if (c == NULL) return;
  if (status == WGPUPopErrorScopeStatus_Success && type != WGPUErrorType_NoError) {
    c->failed = true;
    SDL_snprintf(c->message, sizeof c->message, "%s%.*s",
                 type == WGPUErrorType_OutOfMemory ? "out of memory: " : "",
                 (int)(message.length == WGPU_STRLEN ? SDL_strlen(message.data)
                                                     : message.length),
                 message.data ? message.data : "");
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "sdl_gpu_web: %s failed (%s): %.*s", c->what,
                 type == WGPUErrorType_OutOfMemory ? "out of memory" : "error",
                 (int)(message.length == WGPU_STRLEN ? SDL_strlen(message.data)
                                                     : message.length),
                 message.data ? message.data : "");
  }
  cellDrop(c);
}

/* Errors from the creation between these two land in the cell. */
static void scopeBegin(SDL_GPUDevice *device) {
  wgpuDevicePushErrorScope(device->device, WGPUErrorFilter_OutOfMemory);
  wgpuDevicePushErrorScope(device->device, WGPUErrorFilter_Validation);
}

static void scopeEnd(SDL_GPUDevice *device, ErrorCell *cell) {
  for (int i = 0; i < 2; i++) {
    WGPUPopErrorScopeCallbackInfo info = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
    info.mode = WGPUCallbackMode_AllowSpontaneous;
    info.callback = onScopePopped;
    info.userdata1 = cell;
    if (cell != NULL) cell->refs++;
    wgpuDevicePopErrorScope(device->device, info);
  }
}

static bool cellFailed(const ErrorCell *c) { return c != NULL && c->failed; }

/* ------------------------------------------------------------------ */
/* Formats                                                              */
/* ------------------------------------------------------------------ */

typedef struct FormatInfo {
  WGPUTextureFormat format;
  Uint8 bytes;        /* per texel, or per 4x4 block when compressed */
  Uint8 block;        /* 1, or 4 for block-compressed */
  bool renderable;
  bool resolvable;    /* can be multisampled and resolved */
  bool depth, stencil;
  bool integer;
} FormatInfo;

static FormatInfo formatInfo(SDL_GPUTextureFormat f) {
  FormatInfo i;
  SDL_zero(i);
  i.block = 1;
#define F(sdl, wgpu, b, r, m)                    \
  case SDL_GPU_TEXTUREFORMAT_##sdl:              \
    i.format = WGPUTextureFormat_##wgpu;         \
    i.bytes = b;                                 \
    i.renderable = r;                            \
    i.resolvable = m;                            \
    break;
  switch (f) {
    F(R8_UNORM, R8Unorm, 1, true, true)
    F(R8G8_UNORM, RG8Unorm, 2, true, true)
    F(R8G8B8A8_UNORM, RGBA8Unorm, 4, true, true)
    F(R8G8B8A8_UNORM_SRGB, RGBA8UnormSrgb, 4, true, true)
    F(B8G8R8A8_UNORM, BGRA8Unorm, 4, true, true)
    F(B8G8R8A8_UNORM_SRGB, BGRA8UnormSrgb, 4, true, true)
    F(R16_UNORM, R16Unorm, 2, false, false)
    F(R16G16_UNORM, RG16Unorm, 4, false, false)
    F(R16G16B16A16_UNORM, RGBA16Unorm, 8, false, false)
    F(R10G10B10A2_UNORM, RGB10A2Unorm, 4, true, true)
    F(R8_SNORM, R8Snorm, 1, false, false)
    F(R8G8_SNORM, RG8Snorm, 2, false, false)
    F(R8G8B8A8_SNORM, RGBA8Snorm, 4, false, false)
    F(R16_SNORM, R16Snorm, 2, false, false)
    F(R16G16_SNORM, RG16Snorm, 4, false, false)
    F(R16G16B16A16_SNORM, RGBA16Snorm, 8, false, false)
    F(R16_FLOAT, R16Float, 2, true, true)
    F(R16G16_FLOAT, RG16Float, 4, true, true)
    F(R16G16B16A16_FLOAT, RGBA16Float, 8, true, true)
    F(R32_FLOAT, R32Float, 4, true, false)
    F(R32G32_FLOAT, RG32Float, 8, true, false)
    F(R32G32B32A32_FLOAT, RGBA32Float, 16, true, false)
    F(R11G11B10_UFLOAT, RG11B10Ufloat, 4, false, false)
    F(R8_UINT, R8Uint, 1, true, false)
    F(R8G8_UINT, RG8Uint, 2, true, false)
    F(R8G8B8A8_UINT, RGBA8Uint, 4, true, false)
    F(R16_UINT, R16Uint, 2, true, false)
    F(R16G16_UINT, RG16Uint, 4, true, false)
    F(R16G16B16A16_UINT, RGBA16Uint, 8, true, false)
    F(R32_UINT, R32Uint, 4, true, false)
    F(R32G32_UINT, RG32Uint, 8, true, false)
    F(R32G32B32A32_UINT, RGBA32Uint, 16, true, false)
    F(R8_INT, R8Sint, 1, true, false)
    F(R8G8_INT, RG8Sint, 2, true, false)
    F(R8G8B8A8_INT, RGBA8Sint, 4, true, false)
    F(R16_INT, R16Sint, 2, true, false)
    F(R16G16_INT, RG16Sint, 4, true, false)
    F(R16G16B16A16_INT, RGBA16Sint, 8, true, false)
    F(R32_INT, R32Sint, 4, true, false)
    F(R32G32_INT, RG32Sint, 8, true, false)
    F(R32G32B32A32_INT, RGBA32Sint, 16, true, false)
    F(D16_UNORM, Depth16Unorm, 2, true, false)
    F(D24_UNORM, Depth24Plus, 4, true, false)
    F(D32_FLOAT, Depth32Float, 4, true, false)
    F(D24_UNORM_S8_UINT, Depth24PlusStencil8, 4, true, false)
    F(D32_FLOAT_S8_UINT, Depth32FloatStencil8, 5, true, false)
    F(BC1_RGBA_UNORM, BC1RGBAUnorm, 8, false, false)
    F(BC1_RGBA_UNORM_SRGB, BC1RGBAUnormSrgb, 8, false, false)
    F(BC2_RGBA_UNORM, BC2RGBAUnorm, 16, false, false)
    F(BC2_RGBA_UNORM_SRGB, BC2RGBAUnormSrgb, 16, false, false)
    F(BC3_RGBA_UNORM, BC3RGBAUnorm, 16, false, false)
    F(BC3_RGBA_UNORM_SRGB, BC3RGBAUnormSrgb, 16, false, false)
    F(BC4_R_UNORM, BC4RUnorm, 8, false, false)
    F(BC5_RG_UNORM, BC5RGUnorm, 16, false, false)
    F(BC6H_RGB_FLOAT, BC6HRGBFloat, 16, false, false)
    F(BC6H_RGB_UFLOAT, BC6HRGBUfloat, 16, false, false)
    F(BC7_RGBA_UNORM, BC7RGBAUnorm, 16, false, false)
    F(BC7_RGBA_UNORM_SRGB, BC7RGBAUnormSrgb, 16, false, false)
  default:
    break;
  }
#undef F
  switch (f) {
  case SDL_GPU_TEXTUREFORMAT_D16_UNORM:
  case SDL_GPU_TEXTUREFORMAT_D24_UNORM:
  case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
    i.depth = true;
    i.resolvable = true; /* multisampled, never resolved */
    break;
  case SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT:
  case SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT:
    i.depth = i.stencil = true;
    i.resolvable = true;
    break;
  default:
    break;
  }
  if (f >= SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM &&
      f <= SDL_GPU_TEXTUREFORMAT_BC6H_RGB_UFLOAT) {
    i.block = 4;
  }
  if (f == SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB ||
      f == SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB ||
      f == SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB ||
      f == SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB) {
    i.block = 4;
  }
  i.integer = (f >= SDL_GPU_TEXTUREFORMAT_R8_UINT &&
               f <= SDL_GPU_TEXTUREFORMAT_R32G32B32A32_INT);
  return i;
}

static bool formatUsable(SDL_GPUDevice *device, const FormatInfo *i) {
  if (i->format == WGPUTextureFormat_Undefined) return false;
  switch (i->format) {
  case WGPUTextureFormat_R16Unorm:
  case WGPUTextureFormat_RG16Unorm:
  case WGPUTextureFormat_RGBA16Unorm:
  case WGPUTextureFormat_R16Snorm:
  case WGPUTextureFormat_RG16Snorm:
  case WGPUTextureFormat_RGBA16Snorm:
    return false; /* not in WebGPU without an extension */
  default:
    break;
  }
  if (i->block == 4 && !device->compressionBC) return false;
  if (i->format == WGPUTextureFormat_Depth32FloatStencil8 &&
      !wgpuDeviceHasFeature(device->device, WGPUFeatureName_Depth32FloatStencil8)) {
    return false;
  }
  return true;
}

static Uint32 sampleCountOf(SDL_GPUSampleCount c) {
  return c == SDL_GPU_SAMPLECOUNT_1 ? 1u : 4u; /* 2 and 8 are made with 4 */
}

/* ------------------------------------------------------------------ */
/* Device                                                               */
/* ------------------------------------------------------------------ */

bool SDL_GPUSupportsShaderFormats(SDL_GPUShaderFormat format_flags,
                                  const char *name) {
  if (name != NULL && SDL_strcmp(name, "webgpu") != 0) return false;
  if (webGpuDeviceState() == WEBGPU_DEVICE_FAILED) return false;
  return (format_flags & SDL_GPU_SHADERFORMAT_WGSL) != 0;
}

bool SDL_GPUSupportsProperties(SDL_PropertiesID props) {
  const char *name =
      SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, NULL);
  if (name != NULL && SDL_strcmp(name, "webgpu") != 0) return false;
  return SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_WGSL_BOOLEAN,
                                false);
}

int SDL_GetNumGPUDrivers(void) { return 1; }

const char *SDL_GetGPUDriver(int index) {
  if (index != 0) {
    SDL_SetError("There is one GPU driver on the web");
    return NULL;
  }
  return "webgpu";
}

static WGPUBindGroupLayout makeUniformLayout(WGPUDevice device, WGPUShaderStage stage) {
  WGPUBindGroupLayoutEntry entries[WEBSDL_UNIFORM_SLOTS];
  WGPUBindGroupLayoutDescriptor desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  for (int i = 0; i < WEBSDL_UNIFORM_SLOTS; i++) {
    WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    e.binding = (uint32_t)i;
    e.visibility = stage;
    e.buffer.type = WGPUBufferBindingType_Uniform;
    e.buffer.hasDynamicOffset = true;
    e.buffer.minBindingSize = 0;
    entries[i] = e;
  }
  desc.label = sv("SDL uniforms");
  desc.entryCount = WEBSDL_UNIFORM_SLOTS;
  desc.entries = entries;
  return wgpuDeviceCreateBindGroupLayout(device, &desc);
}

static WebSdlGpuRefused s_deviceRefused;

WebSdlGpuRefused webSdlGpuDeviceRefused(void) { return s_deviceRefused; }

SDL_GPUDevice *SDL_CreateGPUDeviceWithProperties(SDL_PropertiesID props) {
  s_deviceRefused = WEBSDL_REFUSED_OTHER;
  if (!SDL_GPUSupportsProperties(props)) {
    s_deviceRefused = WEBSDL_REFUSED_SHADER_FORMATS;
    SDL_SetError("No GPU driver on the web takes these shader formats "
                 "(WebGPU takes WGSL alone)");
    return NULL;
  }
  if (webGpuDeviceState() == WEBGPU_DEVICE_FAILED) {
    s_deviceRefused = WEBSDL_REFUSED_NO_DEVICE;
    SDL_SetError("No WebGPU device: %s", webGpuDeviceFailure());
    return NULL;
  }
  if (webGpuDeviceState() != WEBGPU_DEVICE_READY) {
    s_deviceRefused = WEBSDL_REFUSED_NOT_YET;
    SDL_SetError("The browser has not handed over a WebGPU device yet: ask for one "
                 "with webGpuPageRequestDevice and try again once "
                 "webGpuPageDeviceReady says so");
    return NULL;
  }
  SDL_GPUDevice *d = SDL_calloc(1, sizeof *d);
  if (d == NULL) return NULL;
  d->device = webGpuDeviceGet();
  d->queue = webGpuDeviceQueue();
  wgpuDeviceAddRef(d->device);
  wgpuQueueAddRef(d->queue);
  d->debug = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN,
                                    true);
  d->pipelinesInBackground = SDL_GetBooleanProperty(
      props, WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_IN_BACKGROUND_BOOLEAN, false);
  d->pipelinesOneAtATime =
      d->pipelinesInBackground &&
      SDL_GetBooleanProperty(props, WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_ONE_AT_A_TIME_BOOLEAN,
                             false);
  d->nextSerial = 1;
  d->float32Filterable =
      wgpuDeviceHasFeature(d->device, WGPUFeatureName_Float32Filterable);
  d->depthClipControl =
      wgpuDeviceHasFeature(d->device, WGPUFeatureName_DepthClipControl);
  d->compressionBC =
      wgpuDeviceHasFeature(d->device, WGPUFeatureName_TextureCompressionBC);
  d->rg11b10Renderable =
      wgpuDeviceHasFeature(d->device, WGPUFeatureName_RG11B10UfloatRenderable);
  WGPULimits limits = WGPU_LIMITS_INIT;
  wgpuDeviceGetLimits(d->device, &limits);
  d->limits = limits;
  if (!d->float32Filterable) {
    /* As SDL's WebGPU driver: R32F and RGBA32F textures are read with
       filtering samplers, which WebGPU allows only with this. */
    s_deviceRefused = WEBSDL_REFUSED_NO_FLOAT_FILTER;
    SDL_SetError("The WebGPU device cannot filter 32-bit float textures "
                 "(float32-filterable)");
    wgpuQueueRelease(d->queue);
    wgpuDeviceRelease(d->device);
    SDL_free(d);
    return NULL;
  }

  WGPUBindGroupLayoutDescriptor emptyDesc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  emptyDesc.label = sv("SDL no textures");
  d->emptyLayout = wgpuDeviceCreateBindGroupLayout(d->device, &emptyDesc);
  WGPUBindGroupDescriptor groupDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  groupDesc.layout = d->emptyLayout;
  d->emptyGroup = wgpuDeviceCreateBindGroup(d->device, &groupDesc);
  d->uniformLayout[0] = makeUniformLayout(d->device, WGPUShaderStage_Vertex);
  d->uniformLayout[1] = makeUniformLayout(d->device, WGPUShaderStage_Fragment);

  d->props = SDL_CreateProperties();
  SDL_SetStringProperty(d->props, SDL_PROP_GPU_DEVICE_NAME_STRING,
                        webGpuDeviceAdapterInfo());
  SDL_SetStringProperty(d->props, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "webgpu");
  SDL_SetStringProperty(d->props, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING,
                        "emdawnwebgpu");
  SDL_SetStringProperty(d->props, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING,
                        webGpuDeviceAdapterInfo());
  d->refusal = webGpuRefusalNew();
  s_deviceRefused = WEBSDL_REFUSED_NONE;
  return d;
}

SDL_GPUDevice *SDL_CreateGPUDevice(SDL_GPUShaderFormat format_flags,
                                   bool debug_mode, const char *name) {
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug_mode);
  SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, name);
  SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_WGSL_BOOLEAN,
                         (format_flags & SDL_GPU_SHADERFORMAT_WGSL) != 0);
  SDL_GPUDevice *d = SDL_CreateGPUDeviceWithProperties(props);
  SDL_DestroyProperties(props);
  return d;
}

static void releaseTextureNow(SDL_GPUTexture *t);
static void releaseBufferNow(SDL_GPUBuffer *b);
static void releaseSamplerNow(SDL_GPUSampler *s);
static void releasePipelineNow(SDL_GPUGraphicsPipeline *p);

/* Textures, buffers, samplers and pipelines released while a command
   buffer was being recorded are let go of once none is: a recorded use of
   a destroyed one would fail, and the command buffer still points at the
   samplers and the pipeline it has bound. */
static void destroyLaterIfIdle(SDL_GPUDevice *d) {
  if (d->openCommandBuffers > 0) return;
  while (d->destroyLater != NULL) {
    SDL_GPUTexture *t = d->destroyLater;
    d->destroyLater = t->nextLater;
    releaseTextureNow(t);
  }
  while (d->destroyLaterBuffers != NULL) {
    SDL_GPUBuffer *b = d->destroyLaterBuffers;
    d->destroyLaterBuffers = b->nextLater;
    releaseBufferNow(b);
  }
  while (d->destroyLaterSamplers != NULL) {
    SDL_GPUSampler *s = d->destroyLaterSamplers;
    d->destroyLaterSamplers = s->nextLater;
    releaseSamplerNow(s);
  }
  while (d->destroyLaterPipelines != NULL) {
    SDL_GPUGraphicsPipeline *p = d->destroyLaterPipelines;
    d->destroyLaterPipelines = p->nextLater;
    releasePipelineNow(p);
  }
}

/* Lets go of a cached bind group and the reference it holds on its
   layout. */
static void groupDrop(CachedGroup *g) {
  if (g->group != NULL) wgpuBindGroupRelease(g->group);
  if (g->layout != NULL) wgpuBindGroupLayoutRelease(g->layout);
  SDL_zerop(g);
}

#if defined(WINBOLO_WEB_GPU_TESTS)
static bool timeDeviceIs(const SDL_GPUDevice *device);
static void timeSlotsRelease(void);
#endif

void SDL_DestroyGPUDevice(SDL_GPUDevice *device) {
  if (device == NULL) return;
  device->openCommandBuffers = 0;
  destroyLaterIfIdle(device);
  /* Downloads the browser has still to map free their own memory when
     their answer comes, and no longer count on the device. */
  while (device->inFlight != NULL) {
    struct Download *dl = device->inFlight;
    device->inFlight = dl->nextInFlight;
    dl->device = NULL;
    dl->prevInFlight = dl->nextInFlight = NULL;
  }
  device->downloadsInFlight = 0;
  for (int i = 0; i < WEBSDL_GROUP_CACHE; i++) groupDrop(&device->groups[i]);
  while (device->freeBlocks != NULL) {
    UniformBlock *b = device->freeBlocks;
    device->freeBlocks = b->next;
    wgpuBindGroupRelease(b->group[0]);
    wgpuBindGroupRelease(b->group[1]);
    wgpuBufferRelease(b->buffer);
    SDL_free(b->staging);
    SDL_free(b);
  }
  while (device->freeCommandBuffers != NULL) {
    SDL_GPUCommandBuffer *c = device->freeCommandBuffers;
    device->freeCommandBuffers = c->nextFree;
    for (int s = 0; s < 2; s++) {
      for (int i = 0; i < WEBSDL_UNIFORM_SLOTS; i++) SDL_free(c->uniforms[s][i].data);
    }
    SDL_free(c->ops);
    SDL_free(c->downloads);
    SDL_free(c);
  }
  if (device->standinDepth) releaseTextureNow(device->standinDepth);
  if (device->standinColour) releaseTextureNow(device->standinColour);
  if (device->standinSampler) {
    wgpuSamplerRelease(device->standinSampler->sampler);
    SDL_free(device->standinSampler);
  }
  if (device->mirrorPipeline) wgpuRenderPipelineRelease(device->mirrorPipeline);
  if (device->mirrorLayout) wgpuBindGroupLayoutRelease(device->mirrorLayout);
#if defined(WINBOLO_WEB_GPU_TESTS)
  if (timeDeviceIs(device)) timeSlotsRelease();
#endif
  wgpuBindGroupRelease(device->emptyGroup);
  wgpuBindGroupLayoutRelease(device->emptyLayout);
  wgpuBindGroupLayoutRelease(device->uniformLayout[0]);
  wgpuBindGroupLayoutRelease(device->uniformLayout[1]);
  SDL_DestroyProperties(device->props);
  wgpuQueueRelease(device->queue);
  wgpuDeviceRelease(device->device);
  /* Reports still to come about its submits let go of it as they come. */
  webGpuRefusalDrop(device->refusal);
  SDL_free(device);
}

const char *SDL_GetGPUDeviceDriver(SDL_GPUDevice *device) {
  if (device == NULL) {
    SDL_InvalidParamError("device");
    return NULL;
  }
  return "webgpu";
}

SDL_GPUShaderFormat SDL_GetGPUShaderFormats(SDL_GPUDevice *device) {
  if (device == NULL) {
    SDL_InvalidParamError("device");
    return SDL_GPU_SHADERFORMAT_INVALID;
  }
  return SDL_GPU_SHADERFORMAT_WGSL;
}

SDL_PropertiesID SDL_GetGPUDeviceProperties(SDL_GPUDevice *device) {
  if (device == NULL) {
    SDL_InvalidParamError("device");
    return 0;
  }
  return device->props;
}

bool SDL_GPUTextureSupportsFormat(SDL_GPUDevice *device, SDL_GPUTextureFormat format,
                                  SDL_GPUTextureType type,
                                  SDL_GPUTextureUsageFlags usage) {
  if (device == NULL) {
    SDL_InvalidParamError("device");
    return false;
  }
  FormatInfo i = formatInfo(format);
  if (!formatUsable(device, &i)) return false;
  if (usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ |
               SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
               SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE |
               SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE)) {
    return false;
  }
  if ((usage & SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) && !i.depth) return false;
  if (usage & SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) {
    bool renderable = i.renderable && !i.depth;
    if (i.format == WGPUTextureFormat_RG11B10Ufloat) renderable = device->rg11b10Renderable;
    if (!renderable) return false;
  }
  if (i.depth && (type == SDL_GPU_TEXTURETYPE_3D)) return false;
  if (i.block == 4 && type == SDL_GPU_TEXTURETYPE_3D) return false;
  return true;
}

bool SDL_GPUTextureSupportsSampleCount(SDL_GPUDevice *device,
                                       SDL_GPUTextureFormat format,
                                       SDL_GPUSampleCount sample_count) {
  if (device == NULL) {
    SDL_InvalidParamError("device");
    return false;
  }
  FormatInfo i = formatInfo(format);
  if (!formatUsable(device, &i)) return false;
  switch (sample_count) {
  case SDL_GPU_SAMPLECOUNT_1:
    return true;
  case SDL_GPU_SAMPLECOUNT_4:
    /* Multisampled colour is only of use resolved, which WebGPU does for
       these formats alone. */
    return i.resolvable && (i.renderable || i.depth);
  default:
    SDL_SetError("WebGPU only supports sample counts 1 and 4");
    return false;
  }
}

/* ------------------------------------------------------------------ */
/* Textures                                                             */
/* ------------------------------------------------------------------ */

SDL_GPUTexture *SDL_CreateGPUTexture(SDL_GPUDevice *device,
                                     const SDL_GPUTextureCreateInfo *createinfo) {
  if (device == NULL || createinfo == NULL) {
    SDL_InvalidParamError(device == NULL ? "device" : "createinfo");
    return NULL;
  }
  if (deviceLost(device)) {
    failLost();
    return NULL;
  }
  FormatInfo fi = formatInfo(createinfo->format);
  if (!formatUsable(device, &fi)) {
    SDL_SetError("Texture format %d is not available on WebGPU", (int)createinfo->format);
    return NULL;
  }
  if (createinfo->width == 0 || createinfo->height == 0 ||
      createinfo->layer_count_or_depth == 0 || createinfo->num_levels == 0) {
    SDL_SetError("A texture needs a size, a layer and a level");
    return NULL;
  }
  if (!SDL_GPUTextureSupportsFormat(device, createinfo->format, createinfo->type,
                                    createinfo->usage)) {
    SDL_SetError("Texture format %d cannot be used that way on WebGPU",
                 (int)createinfo->format);
    return NULL;
  }
  {
    const WGPULimits *l = &device->limits;
    Uint32 most = createinfo->type == SDL_GPU_TEXTURETYPE_3D ? l->maxTextureDimension3D
                                                             : l->maxTextureDimension2D;
    bool layered = createinfo->type != SDL_GPU_TEXTURETYPE_3D;
    if (createinfo->width > most || createinfo->height > most ||
        (layered ? createinfo->layer_count_or_depth > l->maxTextureArrayLayers
                 : createinfo->layer_count_or_depth > most)) {
      SDL_SetError("Texture of %ux%ux%u is past this WebGPU device's limits (%u, %u layers)",
                   (unsigned)createinfo->width, (unsigned)createinfo->height,
                   (unsigned)createinfo->layer_count_or_depth, (unsigned)most,
                   (unsigned)l->maxTextureArrayLayers);
      return NULL;
    }
  }
  if (createinfo->sample_count != SDL_GPU_SAMPLECOUNT_1 &&
      (createinfo->usage & SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
    SDL_SetError("A multisampled texture cannot be sampled");
    return NULL;
  }

  SDL_GPUTexture *t = SDL_calloc(1, sizeof *t);
  if (t == NULL) return NULL;
  t->device = device;
  t->info = *createinfo;
  t->info.props = 0;
  t->format = fi.format;
  t->depth = fi.depth;
  t->stencil = fi.stencil;
  t->samples = sampleCountOf(createinfo->sample_count);
  t->layers = createinfo->type == SDL_GPU_TEXTURETYPE_3D ? 1 : createinfo->layer_count_or_depth;
  t->serial = device->nextSerial++;

  WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
  const char *name = SDL_GetStringProperty(createinfo->props,
                                           SDL_PROP_GPU_TEXTURE_CREATE_NAME_STRING, NULL);
  desc.label = sv(name);
  desc.usage = WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc;
  if (createinfo->usage & SDL_GPU_TEXTUREUSAGE_SAMPLER) {
    desc.usage |= WGPUTextureUsage_TextureBinding;
  }
  if (createinfo->usage & (SDL_GPU_TEXTUREUSAGE_COLOR_TARGET |
                           SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
    desc.usage |= WGPUTextureUsage_RenderAttachment;
  }
  if (t->samples > 1 || fi.depth) {
    /* Neither a multisampled texture nor (in WebGPU) every depth format can
       be written by a copy. */
    desc.usage &= ~(WGPUTextureUsage)WGPUTextureUsage_CopyDst;
    if (t->samples > 1) desc.usage &= ~(WGPUTextureUsage)WGPUTextureUsage_CopySrc;
  }
  if (fi.format == WGPUTextureFormat_Depth24Plus ||
      fi.format == WGPUTextureFormat_Depth24PlusStencil8) {
    desc.usage &= ~(WGPUTextureUsage)WGPUTextureUsage_CopySrc;
  }
  desc.dimension = createinfo->type == SDL_GPU_TEXTURETYPE_3D ? WGPUTextureDimension_3D
                                                              : WGPUTextureDimension_2D;
  desc.size.width = createinfo->width;
  desc.size.height = createinfo->height;
  desc.size.depthOrArrayLayers = createinfo->layer_count_or_depth;
  desc.format = fi.format;
  desc.mipLevelCount = createinfo->num_levels;
  desc.sampleCount = t->samples;
  t->error = cellNew("texture");
  scopeBegin(device);
  t->texture = wgpuDeviceCreateTexture(device->device, &desc);
  scopeEnd(device, t->error);
  if (t->texture == NULL) {
    cellDrop(t->error);
    SDL_free(t);
    SDL_SetError("WebGPU could not make the texture");
    return NULL;
  }
  return t;
}

/* A view for sampling as the slot declares it, made the first time. */
static WGPUTextureView sampleView(SDL_GPUTexture *t, WGPUTextureViewDimension dim) {
  if ((int)dim < 0 || (int)dim >= 7) dim = WGPUTextureViewDimension_2D;
  if (t->sampleViews[dim] == NULL) {
    WGPUTextureViewDescriptor desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    desc.dimension = dim;
    desc.baseMipLevel = 0;
    desc.mipLevelCount = t->info.num_levels;
    desc.baseArrayLayer = 0;
    desc.arrayLayerCount = (dim == WGPUTextureViewDimension_2D) ? 1
                           : (dim == WGPUTextureViewDimension_3D) ? 1
                           : (dim == WGPUTextureViewDimension_Cube) ? 6
                                                                    : t->layers;
    desc.aspect = t->depth ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
    t->sampleViews[dim] = wgpuTextureCreateView(t->texture, &desc);
  }
  return t->sampleViews[dim];
}

/* A view of one level and layer (or depth plane) to draw into. */
static WGPUTextureView targetView(SDL_GPUTexture *t, Uint32 level, Uint32 layer) {
  Uint32 layers = t->layers;
  if (level >= t->info.num_levels) return NULL;
  if (t->info.type == SDL_GPU_TEXTURETYPE_3D) layer = 0;
  if (layer >= layers) return NULL;
  if (t->targetViews == NULL) {
    t->targetViews = SDL_calloc((size_t)t->info.num_levels * layers, sizeof(WGPUTextureView));
    if (t->targetViews == NULL) return NULL;
  }
  WGPUTextureView *slot = &t->targetViews[level * layers + layer];
  if (*slot == NULL) {
    WGPUTextureViewDescriptor desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    desc.dimension = t->info.type == SDL_GPU_TEXTURETYPE_3D ? WGPUTextureViewDimension_3D
                                                            : WGPUTextureViewDimension_2D;
    desc.baseMipLevel = level;
    desc.mipLevelCount = 1;
    desc.baseArrayLayer = layer;
    desc.arrayLayerCount = 1;
    desc.aspect = WGPUTextureAspect_All;
    *slot = wgpuTextureCreateView(t->texture, &desc);
  }
  return *slot;
}

static void purgeGroupsWith(SDL_GPUDevice *d, Uint64 serial) {
  for (int i = 0; i < WEBSDL_GROUP_CACHE; i++) {
    CachedGroup *g = &d->groups[i];
    if (g->group == NULL) continue;
    for (Uint32 k = 0; k < g->count; k++) {
      if ((g->keys[k] >> 2) == serial) {
        groupDrop(g);
        break;
      }
    }
  }
}

static void releaseTextureNow(SDL_GPUTexture *t) {
  for (int i = 0; i < 7; i++) {
    if (t->sampleViews[i]) wgpuTextureViewRelease(t->sampleViews[i]);
  }
  if (t->targetViews) {
    Uint32 n = t->info.num_levels * t->layers;
    for (Uint32 i = 0; i < n; i++) {
      if (t->targetViews[i]) wgpuTextureViewRelease(t->targetViews[i]);
    }
    SDL_free(t->targetViews);
  }
  if (t->mirrorGroup) wgpuBindGroupRelease(t->mirrorGroup);
  if (t->mirror) releaseTextureNow(t->mirror);
  wgpuTextureDestroy(t->texture);
  wgpuTextureRelease(t->texture);
  cellDrop(t->error);
  SDL_free(t);
}

void SDL_ReleaseGPUTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture) {
  if (device == NULL || texture == NULL) return;
  purgeGroupsWith(device, texture->serial);
  if (texture->mirror) purgeGroupsWith(device, texture->mirror->serial);
  if (device->openCommandBuffers > 0) {
    texture->nextLater = device->destroyLater;
    device->destroyLater = texture;
    return;
  }
  releaseTextureNow(texture);
}

void SDL_SetGPUTextureName(SDL_GPUDevice *device, SDL_GPUTexture *texture,
                           const char *text) {
  if (device == NULL || texture == NULL) return;
  wgpuTextureSetLabel(texture->texture, sv(text));
}

/* ------------------------------------------------------------------ */
/* Samplers                                                             */
/* ------------------------------------------------------------------ */

static WGPUAddressMode addressOf(SDL_GPUSamplerAddressMode m) {
  switch (m) {
  case SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT: return WGPUAddressMode_MirrorRepeat;
  case SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE: return WGPUAddressMode_ClampToEdge;
  default: return WGPUAddressMode_Repeat;
  }
}

static WGPUCompareFunction compareOf(SDL_GPUCompareOp op) {
  switch (op) {
  case SDL_GPU_COMPAREOP_NEVER: return WGPUCompareFunction_Never;
  case SDL_GPU_COMPAREOP_LESS: return WGPUCompareFunction_Less;
  case SDL_GPU_COMPAREOP_EQUAL: return WGPUCompareFunction_Equal;
  case SDL_GPU_COMPAREOP_LESS_OR_EQUAL: return WGPUCompareFunction_LessEqual;
  case SDL_GPU_COMPAREOP_GREATER: return WGPUCompareFunction_Greater;
  case SDL_GPU_COMPAREOP_NOT_EQUAL: return WGPUCompareFunction_NotEqual;
  case SDL_GPU_COMPAREOP_GREATER_OR_EQUAL: return WGPUCompareFunction_GreaterEqual;
  case SDL_GPU_COMPAREOP_ALWAYS: return WGPUCompareFunction_Always;
  default: return WGPUCompareFunction_Always;
  }
}

SDL_GPUSampler *SDL_CreateGPUSampler(SDL_GPUDevice *device,
                                     const SDL_GPUSamplerCreateInfo *createinfo) {
  if (device == NULL || createinfo == NULL) {
    SDL_InvalidParamError(device == NULL ? "device" : "createinfo");
    return NULL;
  }
  if (deviceLost(device)) {
    failLost();
    return NULL;
  }
  WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
  desc.label = sv(SDL_GetStringProperty(createinfo->props,
                                        SDL_PROP_GPU_SAMPLER_CREATE_NAME_STRING, NULL));
  desc.addressModeU = addressOf(createinfo->address_mode_u);
  desc.addressModeV = addressOf(createinfo->address_mode_v);
  desc.addressModeW = addressOf(createinfo->address_mode_w);
  desc.magFilter = createinfo->mag_filter == SDL_GPU_FILTER_LINEAR ? WGPUFilterMode_Linear
                                                                   : WGPUFilterMode_Nearest;
  desc.minFilter = createinfo->min_filter == SDL_GPU_FILTER_LINEAR ? WGPUFilterMode_Linear
                                                                   : WGPUFilterMode_Nearest;
  desc.mipmapFilter = createinfo->mipmap_mode == SDL_GPU_SAMPLERMIPMAPMODE_LINEAR
                          ? WGPUMipmapFilterMode_Linear
                          : WGPUMipmapFilterMode_Nearest;
  desc.lodMinClamp = createinfo->min_lod;
  desc.lodMaxClamp = createinfo->max_lod;
  if (desc.lodMaxClamp < desc.lodMinClamp) desc.lodMaxClamp = desc.lodMinClamp;
  desc.compare = createinfo->enable_compare ? compareOf(createinfo->compare_op)
                                            : WGPUCompareFunction_Undefined;
  desc.maxAnisotropy = 1;
  if (createinfo->enable_anisotropy && createinfo->max_anisotropy > 1.0f &&
      desc.magFilter == WGPUFilterMode_Linear && desc.minFilter == WGPUFilterMode_Linear &&
      desc.mipmapFilter == WGPUMipmapFilterMode_Linear) {
    desc.maxAnisotropy = (uint16_t)SDL_min(createinfo->max_anisotropy, 16.0f);
  }
  /* WebGPU has no mip bias; SDL's is dropped. */
  SDL_GPUSampler *s = SDL_calloc(1, sizeof *s);
  if (s == NULL) return NULL;
  s->device = device;
  s->serial = device->nextSerial++;
  s->comparison = createinfo->enable_compare;
  s->filtering = desc.magFilter == WGPUFilterMode_Linear ||
                 desc.minFilter == WGPUFilterMode_Linear ||
                 desc.mipmapFilter == WGPUMipmapFilterMode_Linear;
  s->sampler = wgpuDeviceCreateSampler(device->device, &desc);
  if (s->sampler == NULL) {
    SDL_free(s);
    SDL_SetError("WebGPU could not make the sampler");
    return NULL;
  }
  return s;
}

static void releaseSamplerNow(SDL_GPUSampler *s) {
  wgpuSamplerRelease(s->sampler);
  SDL_free(s);
}

void SDL_ReleaseGPUSampler(SDL_GPUDevice *device, SDL_GPUSampler *sampler) {
  if (device == NULL || sampler == NULL) return;
  purgeGroupsWith(device, sampler->serial);
  if (device->openCommandBuffers > 0) {
    sampler->nextLater = device->destroyLaterSamplers;
    device->destroyLaterSamplers = sampler;
    return;
  }
  releaseSamplerNow(sampler);
}

/* ------------------------------------------------------------------ */
/* Buffers and transfer buffers                                         */
/* ------------------------------------------------------------------ */

SDL_GPUBuffer *SDL_CreateGPUBuffer(SDL_GPUDevice *device,
                                   const SDL_GPUBufferCreateInfo *createinfo) {
  if (device == NULL || createinfo == NULL) {
    SDL_InvalidParamError(device == NULL ? "device" : "createinfo");
    return NULL;
  }
  if (deviceLost(device)) {
    failLost();
    return NULL;
  }
  /* As SDL's own front end: no buffer under 4 bytes. */
  if (createinfo->size < 4) {
    SDL_SetError("Cannot create a buffer with size less than 4 bytes");
    return NULL;
  }
  if (createinfo->usage & (SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ |
                           SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                           SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE)) {
    SDL_SetError("Storage buffers are not available in the web GPU layer");
    return NULL;
  }
  if ((Uint64)alignUp(createinfo->size, 4u) > device->limits.maxBufferSize) {
    SDL_SetError("Buffer of %u bytes is past this WebGPU device's limit (%llu)",
                 (unsigned)createinfo->size, (unsigned long long)device->limits.maxBufferSize);
    return NULL;
  }
  SDL_GPUBuffer *b = SDL_calloc(1, sizeof *b);
  if (b == NULL) return NULL;
  b->device = device;
  b->size = createinfo->size;
  WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
  desc.label = sv(SDL_GetStringProperty(createinfo->props,
                                        SDL_PROP_GPU_BUFFER_CREATE_NAME_STRING, NULL));
  desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
  if (createinfo->usage & SDL_GPU_BUFFERUSAGE_VERTEX) desc.usage |= WGPUBufferUsage_Vertex;
  if (createinfo->usage & SDL_GPU_BUFFERUSAGE_INDEX) desc.usage |= WGPUBufferUsage_Index;
  if (createinfo->usage & SDL_GPU_BUFFERUSAGE_INDIRECT) {
    desc.usage |= WGPUBufferUsage_Indirect;
  }
  /* Copies and queue writes go in whole 4-byte words. */
  desc.size = alignUp(createinfo->size > 0 ? createinfo->size : 4u, 4u);
  b->error = cellNew("buffer");
  scopeBegin(device);
  b->buffer = wgpuDeviceCreateBuffer(device->device, &desc);
  scopeEnd(device, b->error);
  if (b->buffer == NULL) {
    cellDrop(b->error);
    SDL_free(b);
    SDL_SetError("WebGPU could not make the buffer");
    return NULL;
  }
  return b;
}

static void releaseBufferNow(SDL_GPUBuffer *b) {
  wgpuBufferDestroy(b->buffer);
  wgpuBufferRelease(b->buffer);
  cellDrop(b->error);
  SDL_free(b);
}

void SDL_ReleaseGPUBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer) {
  if (device == NULL || buffer == NULL) return;
  if (device->openCommandBuffers > 0) {
    buffer->nextLater = device->destroyLaterBuffers;
    device->destroyLaterBuffers = buffer;
    return;
  }
  releaseBufferNow(buffer);
}

void SDL_SetGPUBufferName(SDL_GPUDevice *device, SDL_GPUBuffer *buffer,
                          const char *text) {
  if (device == NULL || buffer == NULL) return;
  wgpuBufferSetLabel(buffer->buffer, sv(text));
}

static TransferBlock *blockNew(SDL_GPUTransferBuffer *owner) {
  TransferBlock *b = SDL_calloc(1, sizeof *b);
  if (b == NULL) return NULL;
  b->data = SDL_malloc(alignUp(owner->size, 4u) + 4u);
  if (b->data == NULL) {
    SDL_free(b);
    return NULL;
  }
  b->owner = owner;
  b->next = owner->blocks;
  owner->blocks = b;
  return b;
}

SDL_GPUTransferBuffer *SDL_CreateGPUTransferBuffer(
    SDL_GPUDevice *device, const SDL_GPUTransferBufferCreateInfo *createinfo) {
  if (device == NULL || createinfo == NULL) {
    SDL_InvalidParamError(device == NULL ? "device" : "createinfo");
    return NULL;
  }
  if (deviceLost(device)) {
    failLost();
    return NULL;
  }
  /* As SDL's own front end: no transfer buffer under 4 bytes. */
  if (createinfo->size < 4) {
    SDL_SetError("Cannot create a transfer buffer with size less than 4 bytes");
    return NULL;
  }
  SDL_GPUTransferBuffer *t = SDL_calloc(1, sizeof *t);
  if (t == NULL) return NULL;
  t->device = device;
  t->usage = createinfo->usage;
  t->size = createinfo->size;
  t->current = blockNew(t);
  if (t->current == NULL) {
    SDL_free(t);
    SDL_SetError("Out of memory for a transfer buffer of %u bytes",
                 (unsigned)createinfo->size);
    return NULL;
  }
  return t;
}

/* Frees a block nothing uses any more once its transfer buffer has been
   released. A live buffer keeps its blocks for cycling, and
   SDL_MapGPUTransferBuffer frees the spare ones past a few. */
static void blockSettle(TransferBlock *b) {
  if (b->pending > 0) return;
  if (b->orphan) {
    SDL_free(b->data);
    SDL_free(b);
  }
}

void SDL_ReleaseGPUTransferBuffer(SDL_GPUDevice *device,
                                  SDL_GPUTransferBuffer *transfer_buffer) {
  if (device == NULL || transfer_buffer == NULL) return;
  TransferBlock *b = transfer_buffer->blocks;
  while (b != NULL) {
    TransferBlock *next = b->next;
    b->orphan = true;
    b->owner = NULL;
    blockSettle(b);
    b = next;
  }
  SDL_free(transfer_buffer);
}

void *SDL_MapGPUTransferBuffer(SDL_GPUDevice *device,
                               SDL_GPUTransferBuffer *transfer_buffer, bool cycle) {
  if (device == NULL || transfer_buffer == NULL) {
    SDL_InvalidParamError(device == NULL ? "device" : "transfer_buffer");
    return NULL;
  }
  SDL_GPUTransferBuffer *t = transfer_buffer;
  if (t->usage == SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD && t->current->pending > 0) {
    /* Recorded uploads still want what is there: these writes go into
       memory of their own. Without cycling it starts as a copy, so what is
       not written keeps its contents, as SDL promises. */
    TransferBlock *fresh = NULL;
    for (TransferBlock *b = t->blocks; b != NULL; b = b->next) {
      if (b != t->current && b->pending == 0) {
        fresh = b;
        break;
      }
    }
    if (fresh == NULL) fresh = blockNew(t);
    if (fresh == NULL) {
      SDL_OutOfMemory();
      return NULL;
    }
    if (!cycle) SDL_memcpy(fresh->data, t->current->data, t->size);
    t->current = fresh;
    /* Keep at most three blocks that nothing uses. */
    int idle = 0;
    TransferBlock **link = &t->blocks;
    while (*link != NULL) {
      TransferBlock *b = *link;
      if (b != t->current && b->pending == 0 && ++idle > 2) {
        *link = b->next;
        SDL_free(b->data);
        SDL_free(b);
        continue;
      }
      link = &b->next;
    }
  }
  return t->current->data;
}

void SDL_UnmapGPUTransferBuffer(SDL_GPUDevice *device,
                                SDL_GPUTransferBuffer *transfer_buffer) {
  (void)device;
  (void)transfer_buffer;
}

/* ------------------------------------------------------------------ */
/* Shaders                                                              */
/* ------------------------------------------------------------------ */

static const char *skipSpace(const char *p, const char *end) {
  while (p < end) {
    if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
      p++;
    } else if (p + 1 < end && p[0] == '/' && p[1] == '/') {
      while (p < end && *p != '\n') p++;
    } else if (p + 1 < end && p[0] == '/' && p[1] == '*') {
      p += 2;
      while (p + 1 < end && !(p[0] == '*' && p[1] == '/')) p++;
      p = p + 2 < end ? p + 2 : end;
    } else {
      break;
    }
  }
  return p;
}

static bool startsWith(const char *p, const char *end, const char *word) {
  size_t n = SDL_strlen(word);
  return (size_t)(end - p) >= n && SDL_memcmp(p, word, n) == 0;
}

/* Reads the resources the WGSL declares into the shader's slot table.
   False, with the error set, where it declares something this layer
   does not take. */
static bool readDeclarations(SDL_GPUShader *s, const char *code, size_t size) {
  const char *p = code, *end = code + size;
  int texGroup = s->stage == SDL_GPU_SHADERSTAGE_VERTEX ? 0 : 2;
  int uniGroup = texGroup + 1;
  while (p < end) {
    const char *at = SDL_strstr(p, "@group(");
    if (at == NULL || at >= end) break;
    p = at + 7;
    int group = SDL_atoi(p);
    const char *b = SDL_strstr(p, "@binding(");
    if (b == NULL || b >= end) break;
    int binding = SDL_atoi(b + 9);
    p = SDL_strchr(b, ')');
    if (p == NULL) break;
    p = skipSpace(p + 1, end);
    if (!startsWith(p, end, "var")) continue;
    p += 3;
    bool uniform = false, storage = false;
    if (p < end && *p == '<') {
      uniform = startsWith(p, end, "<uniform>");
      storage = startsWith(p, end, "<storage");
      p = SDL_strchr(p, '>');
      if (p == NULL) break;
      p++;
    }
    const char *colon = SDL_strchr(p, ':');
    if (colon == NULL) break;
    const char *type = skipSpace(colon + 1, end);
    if (storage || startsWith(type, end, "texture_storage")) {
      return SDL_SetError("Storage resources are not available in the web GPU layer");
    }
    if (uniform) {
      if (group != uniGroup || binding < 0 || binding >= WEBSDL_UNIFORM_SLOTS) {
        return SDL_SetError("WGSL uniform at @group(%d) @binding(%d): a %s shader's "
                            "uniform slot n is @group(%d) @binding(n), n below %d",
                            group, binding,
                            texGroup == 0 ? "vertex" : "fragment", uniGroup,
                            WEBSDL_UNIFORM_SLOTS);
      }
      continue;
    }
    /* A binding outside the table (below 0 included) is refused before
       its slot is looked up. */
    if (group != texGroup || binding < 0 || binding >= 2 * WEBSDL_SLOTS) {
      return SDL_SetError("WGSL resource at @group(%d) @binding(%d): a %s shader's "
                          "texture slot n is @group(%d) @binding(2n), its sampler "
                          "@binding(2n + 1)",
                          group, binding, texGroup == 0 ? "vertex" : "fragment",
                          texGroup);
    }
    SlotDecl *slot = &s->slots[binding / 2];
    if ((binding & 1) == 1) {
      if (!startsWith(type, end, "sampler")) {
        return SDL_SetError("WGSL @binding(%d) should be a sampler", binding);
      }
      slot->sampler = true;
      slot->comparison = startsWith(type, end, "sampler_comparison");
      continue;
    }
    if (!startsWith(type, end, "texture_")) {
      return SDL_SetError("WGSL @binding(%d) should be a texture", binding);
    }
    const char *t = type + 8;
    bool depthType = startsWith(t, end, "depth_");
    if (depthType) t += 6;
    slot->multisampled = startsWith(t, end, "multisampled_");
    if (slot->multisampled) t += 13;
    if (startsWith(t, end, "2d_array")) {
      slot->dimension = WGPUTextureViewDimension_2DArray;
    } else if (startsWith(t, end, "2d")) {
      slot->dimension = WGPUTextureViewDimension_2D;
    } else if (startsWith(t, end, "cube_array")) {
      slot->dimension = WGPUTextureViewDimension_CubeArray;
    } else if (startsWith(t, end, "cube")) {
      slot->dimension = WGPUTextureViewDimension_Cube;
    } else if (startsWith(t, end, "3d")) {
      slot->dimension = WGPUTextureViewDimension_3D;
    } else {
      return SDL_SetError("WGSL @binding(%d): texture type not taken", binding);
    }
    if (depthType) {
      slot->kind = SLOT_DEPTH;
    } else {
      const char *lt = SDL_strchr(t, '<');
      if (lt != NULL && lt < end && startsWith(lt, end, "<i32")) {
        slot->kind = SLOT_SINT;
      } else if (lt != NULL && lt < end && startsWith(lt, end, "<u32")) {
        slot->kind = SLOT_UINT;
      } else {
        slot->kind = SLOT_FLOAT; /* settled below once samplers are known */
      }
    }
  }
  for (int i = 0; i < WEBSDL_SLOTS; i++) {
    SlotDecl *slot = &s->slots[i];
    if (slot->kind == SLOT_UNUSED) {
      slot->sampler = false;
      continue;
    }
    if ((Uint32)i >= s->numSamplers) {
      return SDL_SetError("The WGSL declares texture slot %d but num_samplers is %u", i,
                          (unsigned)s->numSamplers);
    }
    if (slot->kind == SLOT_FLOAT && !slot->sampler) slot->kind = SLOT_UNFILTERABLE;
  }
  return true;
}

static WGPUBindGroupLayout makeSlotLayout(SDL_GPUDevice *d, const SlotDecl *slots,
                                          WGPUShaderStage stage) {
  WGPUBindGroupLayoutEntry entries[2 * WEBSDL_SLOTS];
  size_t n = 0;
  for (int i = 0; i < WEBSDL_SLOTS; i++) {
    const SlotDecl *s = &slots[i];
    if (s->kind == SLOT_UNUSED) continue;
    WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    e.binding = (uint32_t)(2 * i);
    e.visibility = stage;
    e.texture.viewDimension = (WGPUTextureViewDimension)s->dimension;
    e.texture.multisampled = s->multisampled;
    switch (s->kind) {
    case SLOT_DEPTH: e.texture.sampleType = WGPUTextureSampleType_Depth; break;
    case SLOT_UNFILTERABLE:
      e.texture.sampleType = WGPUTextureSampleType_UnfilterableFloat;
      break;
    case SLOT_SINT: e.texture.sampleType = WGPUTextureSampleType_Sint; break;
    case SLOT_UINT: e.texture.sampleType = WGPUTextureSampleType_Uint; break;
    default: e.texture.sampleType = WGPUTextureSampleType_Float; break;
    }
    entries[n++] = e;
    if (s->sampler) {
      WGPUBindGroupLayoutEntry se = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
      se.binding = (uint32_t)(2 * i + 1);
      se.visibility = stage;
      /* WebGPU samples a depth texture only with a non-filtering or a
         comparison sampler. */
      se.sampler.type = s->comparison           ? WGPUSamplerBindingType_Comparison
                        : s->kind == SLOT_DEPTH ? WGPUSamplerBindingType_NonFiltering
                                                : WGPUSamplerBindingType_Filtering;
      entries[n++] = se;
    }
  }
  if (n == 0) return NULL;
  WGPUBindGroupLayoutDescriptor desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  desc.label = sv("SDL textures");
  desc.entryCount = n;
  desc.entries = entries;
  return wgpuDeviceCreateBindGroupLayout(d->device, &desc);
}

/* A line on the browser's console with the page time, for the stages of
   making shaders and pipelines on a device that makes its pipelines in the
   background: where a hand tester's wait goes. */
static void timing(const char *fmt, ...) {
  char line[256];
  va_list ap;
  va_start(ap, fmt);
  SDL_vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  printf("sdl_gpu_web: at %.0f ms: %s\n", emscripten_performance_now(), line);
}

typedef struct ShaderTiming {
  int number;
  double handedAt;
} ShaderTiming;

static int s_shadersHanded;

/* The browser's answer about a shader handed over: it has read the WGSL
   by now. Asking never waits. */
static void shaderReady(WGPUCompilationInfoRequestStatus status,
                        const WGPUCompilationInfo *info, void *u1, void *u2) {
  ShaderTiming *t = u1;
  (void)u2;
  if (t == NULL) return;
  int errors = 0;
  size_t count = info != NULL ? info->messageCount : 0;
  for (size_t i = 0; i < count; i++) {
    if (info->messages[i].type == WGPUCompilationMessageType_Error) errors++;
  }
  timing("shader %d read by the browser %.0f ms after it was handed over%s (%d errors, "
         "%d other messages)",
         t->number, emscripten_get_now() - t->handedAt,
         status == WGPUCompilationInfoRequestStatus_Success ? "" : ", no answer", errors,
         (int)count - errors);
  SDL_free(t);
}

SDL_GPUShader *SDL_CreateGPUShader(SDL_GPUDevice *device,
                                   const SDL_GPUShaderCreateInfo *createinfo) {
  if (device == NULL || createinfo == NULL) {
    SDL_InvalidParamError(device == NULL ? "device" : "createinfo");
    return NULL;
  }
  if (deviceLost(device)) {
    failLost();
    return NULL;
  }
  if (createinfo->format != SDL_GPU_SHADERFORMAT_WGSL) {
    SDL_SetError("The web GPU layer takes WGSL shaders alone");
    return NULL;
  }
  if (createinfo->code == NULL || createinfo->code_size == 0 ||
      createinfo->entrypoint == NULL) {
    SDL_SetError("A shader needs its code and entry point");
    return NULL;
  }
  if (createinfo->num_storage_buffers > 0 || createinfo->num_storage_textures > 0) {
    SDL_SetError("Storage resources are not available in the web GPU layer");
    return NULL;
  }
  if (createinfo->num_samplers > WEBSDL_SLOTS ||
      createinfo->num_uniform_buffers > WEBSDL_UNIFORM_SLOTS) {
    SDL_SetError("Too many samplers or uniform buffers for one shader stage");
    return NULL;
  }
  SDL_GPUShader *s = SDL_calloc(1, sizeof *s);
  if (s == NULL) return NULL;
  s->device = device;
  s->stage = createinfo->stage;
  s->numSamplers = createinfo->num_samplers;
  s->numUniforms = createinfo->num_uniform_buffers;
  s->entry = SDL_strdup(createinfo->entrypoint);
  if (!readDeclarations(s, (const char *)createinfo->code, createinfo->code_size)) {
    SDL_free(s->entry);
    SDL_free(s);
    return NULL;
  }
  s->layout = makeSlotLayout(device, s->slots,
                             s->stage == SDL_GPU_SHADERSTAGE_VERTEX
                                 ? WGPUShaderStage_Vertex
                                 : WGPUShaderStage_Fragment);
  WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
  wgsl.code.data = (const char *)createinfo->code;
  wgsl.code.length = createinfo->code_size;
  /* A NUL at the end is not part of the WGSL. */
  while (wgsl.code.length > 0 && wgsl.code.data[wgsl.code.length - 1] == '\0') {
    wgsl.code.length--;
  }
  WGPUShaderModuleDescriptor desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  desc.nextInChain = &wgsl.chain;
  desc.label = sv(SDL_GetStringProperty(createinfo->props,
                                        SDL_PROP_GPU_SHADER_CREATE_NAME_STRING, NULL));
  s->error = cellNew("shader");
  double began = emscripten_get_now();
  scopeBegin(device);
  s->module = wgpuDeviceCreateShaderModule(device->device, &desc);
  scopeEnd(device, s->error);
  if (s->module != NULL && device->pipelinesInBackground) {
    ShaderTiming *t = SDL_malloc(sizeof *t);
    if (t != NULL) {
      t->number = ++s_shadersHanded;
      t->handedAt = emscripten_get_now();
      timing("shader %d (%s, %u KB of WGSL) handed to the browser in %.1f ms", t->number,
             s->stage == SDL_GPU_SHADERSTAGE_VERTEX ? "vertex" : "fragment",
             (unsigned)(wgsl.code.length / 1024), t->handedAt - began);
      WGPUCompilationInfoCallbackInfo cb = WGPU_COMPILATION_INFO_CALLBACK_INFO_INIT;
      cb.mode = WGPUCallbackMode_AllowSpontaneous;
      cb.callback = shaderReady;
      cb.userdata1 = t;
      wgpuShaderModuleGetCompilationInfo(s->module, cb);
    }
  }
  if (s->module == NULL) {
    if (s->layout) wgpuBindGroupLayoutRelease(s->layout);
    cellDrop(s->error);
    SDL_free(s->entry);
    SDL_free(s);
    SDL_SetError("WebGPU could not make the shader");
    return NULL;
  }
  return s;
}

void SDL_ReleaseGPUShader(SDL_GPUDevice *device, SDL_GPUShader *shader) {
  if (device == NULL || shader == NULL) return;
  if (shader->layout) wgpuBindGroupLayoutRelease(shader->layout);
  wgpuShaderModuleRelease(shader->module);
  cellDrop(shader->error);
  SDL_free(shader->entry);
  SDL_free(shader);
}

/* ------------------------------------------------------------------ */
/* Pipelines                                                            */
/* ------------------------------------------------------------------ */

static WGPUVertexFormat vertexFormatOf(SDL_GPUVertexElementFormat f) {
  switch (f) {
  case SDL_GPU_VERTEXELEMENTFORMAT_INT: return WGPUVertexFormat_Sint32;
  case SDL_GPU_VERTEXELEMENTFORMAT_INT2: return WGPUVertexFormat_Sint32x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_INT3: return WGPUVertexFormat_Sint32x3;
  case SDL_GPU_VERTEXELEMENTFORMAT_INT4: return WGPUVertexFormat_Sint32x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_UINT: return WGPUVertexFormat_Uint32;
  case SDL_GPU_VERTEXELEMENTFORMAT_UINT2: return WGPUVertexFormat_Uint32x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_UINT3: return WGPUVertexFormat_Uint32x3;
  case SDL_GPU_VERTEXELEMENTFORMAT_UINT4: return WGPUVertexFormat_Uint32x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT: return WGPUVertexFormat_Float32;
  case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2: return WGPUVertexFormat_Float32x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3: return WGPUVertexFormat_Float32x3;
  case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4: return WGPUVertexFormat_Float32x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_BYTE2: return WGPUVertexFormat_Sint8x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_BYTE4: return WGPUVertexFormat_Sint8x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE2: return WGPUVertexFormat_Uint8x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4: return WGPUVertexFormat_Uint8x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_BYTE2_NORM: return WGPUVertexFormat_Snorm8x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM: return WGPUVertexFormat_Snorm8x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE2_NORM: return WGPUVertexFormat_Unorm8x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM: return WGPUVertexFormat_Unorm8x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_SHORT2: return WGPUVertexFormat_Sint16x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_SHORT4: return WGPUVertexFormat_Sint16x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_USHORT2: return WGPUVertexFormat_Uint16x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_USHORT4: return WGPUVertexFormat_Uint16x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM: return WGPUVertexFormat_Snorm16x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_SHORT4_NORM: return WGPUVertexFormat_Snorm16x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM: return WGPUVertexFormat_Unorm16x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM: return WGPUVertexFormat_Unorm16x4;
  case SDL_GPU_VERTEXELEMENTFORMAT_HALF2: return WGPUVertexFormat_Float16x2;
  case SDL_GPU_VERTEXELEMENTFORMAT_HALF4: return WGPUVertexFormat_Float16x4;
  default: return (WGPUVertexFormat)0;
  }
}

static WGPUBlendFactor blendFactorOf(SDL_GPUBlendFactor f) {
  switch (f) {
  case SDL_GPU_BLENDFACTOR_ZERO: return WGPUBlendFactor_Zero;
  case SDL_GPU_BLENDFACTOR_ONE: return WGPUBlendFactor_One;
  case SDL_GPU_BLENDFACTOR_SRC_COLOR: return WGPUBlendFactor_Src;
  case SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR: return WGPUBlendFactor_OneMinusSrc;
  case SDL_GPU_BLENDFACTOR_DST_COLOR: return WGPUBlendFactor_Dst;
  case SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR: return WGPUBlendFactor_OneMinusDst;
  case SDL_GPU_BLENDFACTOR_SRC_ALPHA: return WGPUBlendFactor_SrcAlpha;
  case SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA: return WGPUBlendFactor_OneMinusSrcAlpha;
  case SDL_GPU_BLENDFACTOR_DST_ALPHA: return WGPUBlendFactor_DstAlpha;
  case SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA: return WGPUBlendFactor_OneMinusDstAlpha;
  case SDL_GPU_BLENDFACTOR_CONSTANT_COLOR: return WGPUBlendFactor_Constant;
  case SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR:
    return WGPUBlendFactor_OneMinusConstant;
  case SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE: return WGPUBlendFactor_SrcAlphaSaturated;
  default: return WGPUBlendFactor_One;
  }
}

static WGPUBlendOperation blendOpOf(SDL_GPUBlendOp op) {
  switch (op) {
  case SDL_GPU_BLENDOP_SUBTRACT: return WGPUBlendOperation_Subtract;
  case SDL_GPU_BLENDOP_REVERSE_SUBTRACT: return WGPUBlendOperation_ReverseSubtract;
  case SDL_GPU_BLENDOP_MIN: return WGPUBlendOperation_Min;
  case SDL_GPU_BLENDOP_MAX: return WGPUBlendOperation_Max;
  default: return WGPUBlendOperation_Add;
  }
}

static WGPUStencilOperation stencilOpOf(SDL_GPUStencilOp op) {
  switch (op) {
  case SDL_GPU_STENCILOP_ZERO: return WGPUStencilOperation_Zero;
  case SDL_GPU_STENCILOP_REPLACE: return WGPUStencilOperation_Replace;
  case SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP: return WGPUStencilOperation_IncrementClamp;
  case SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP: return WGPUStencilOperation_DecrementClamp;
  case SDL_GPU_STENCILOP_INVERT: return WGPUStencilOperation_Invert;
  case SDL_GPU_STENCILOP_INCREMENT_AND_WRAP: return WGPUStencilOperation_IncrementWrap;
  case SDL_GPU_STENCILOP_DECREMENT_AND_WRAP: return WGPUStencilOperation_DecrementWrap;
  default: return WGPUStencilOperation_Keep;
  }
}

static WGPUStencilFaceState stencilFaceOf(const SDL_GPUStencilOpState *s) {
  WGPUStencilFaceState f;
  f.compare = compareOf(s->compare_op);
  f.failOp = stencilOpOf(s->fail_op);
  f.depthFailOp = stencilOpOf(s->depth_fail_op);
  f.passOp = stencilOpOf(s->pass_op);
  return f;
}

/* Frees a pipeline and lets go of its error record. */
static void freePipeline(SDL_GPUGraphicsPipeline *p) {
  if (p->pipeline != NULL) wgpuRenderPipelineRelease(p->pipeline);
  cellDrop(p->error);
  SDL_free(p);
}

/* The pipelines kept to be handed over one at a time, in the order they
   were made; whether one is with the browser, and whether the next is
   already due. */
static SDL_GPUGraphicsPipeline *s_laterFirst, *s_laterLast;
static bool s_oneWithBrowser, s_nextDue;

#define WEBSDL_ONE_AT_A_TIME_GAP_MS 16.0 /* between one coming and the next asked for: a frame */

static void pipelineMade(WGPUCreatePipelineAsyncStatus status, WGPURenderPipeline pipeline,
                         WGPUStringView message, void *u1, void *u2);

static void askFree(PipelineAsk *a) {
  if (a == NULL) return;
  if (a->desc.layout) wgpuPipelineLayoutRelease(a->desc.layout);
  if (a->desc.vertex.module) wgpuShaderModuleRelease(a->desc.vertex.module);
  if (a->fragment.module) wgpuShaderModuleRelease(a->fragment.module);
  if (a->device) wgpuDeviceRelease(a->device);
  SDL_free(a->vertexEntry);
  SDL_free(a->fragmentEntry);
  SDL_free(a->label);
  SDL_free(a);
}

/* Hands p's pipeline to the browser to build in the background. */
static void askBrowser(SDL_GPUGraphicsPipeline *p, WGPUDevice device,
                       const WGPURenderPipelineDescriptor *desc) {
  WGPUCreateRenderPipelineAsyncCallbackInfo made =
      WGPU_CREATE_RENDER_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
  made.mode = WGPUCallbackMode_AllowSpontaneous;
  made.callback = pipelineMade;
  made.userdata1 = p;
  p->askedAt = emscripten_get_now();
  timing("pipeline %d handed to the browser (%d of %d still to come)", p->number,
         s_background.waiting, s_background.asked);
  wgpuDeviceCreateRenderPipelineAsync(device, desc, made);
}

/* The next kept pipeline to the browser, a released one let go of instead. */
static void askNextLater(void *unused) {
  (void)unused;
  s_nextDue = false;
  while (s_laterFirst != NULL && !s_oneWithBrowser) {
    SDL_GPUGraphicsPipeline *p = s_laterFirst;
    s_laterFirst = p->later;
    if (s_laterFirst == NULL) s_laterLast = NULL;
    p->later = NULL;
    PipelineAsk *a = p->ask;
    p->ask = NULL;
    if (p->released) {
      /* Nobody wants it now: never built. */
      s_background.waiting--;
      askFree(a);
      freePipeline(p);
      continue;
    }
    s_oneWithBrowser = true;
    askBrowser(p, a->device, &a->desc);
    askFree(a);
  }
}

/* Keeps p's pipeline, its description copied with all it points to, to be
   handed over when the one with the browser has come. False when there is
   no memory for it. */
static bool askLater(SDL_GPUGraphicsPipeline *p, WGPUDevice device,
                     const WGPURenderPipelineDescriptor *desc) {
  PipelineAsk *a = SDL_calloc(1, sizeof *a);
  if (a == NULL) return false;
  a->desc = *desc;
  a->vertexEntry = SDL_strdup(desc->vertex.entryPoint.data ? desc->vertex.entryPoint.data : "");
  a->fragmentEntry = SDL_strdup(desc->fragment->entryPoint.data ? desc->fragment->entryPoint.data
                                                                : "");
  a->label = desc->label.data != NULL ? SDL_strdup(desc->label.data) : NULL;
  if (a->vertexEntry == NULL || a->fragmentEntry == NULL) {
    SDL_free(a->vertexEntry);
    SDL_free(a->fragmentEntry);
    SDL_free(a->label);
    SDL_free(a);
    return false;
  }
  a->device = device;
  wgpuDeviceAddRef(device);
  wgpuPipelineLayoutAddRef(desc->layout);
  wgpuShaderModuleAddRef(desc->vertex.module);
  wgpuShaderModuleAddRef(desc->fragment->module);
  a->desc.label = sv(a->label);
  a->desc.vertex.entryPoint = sv(a->vertexEntry);
  size_t nb = desc->vertex.bufferCount;
  if (nb > SDL_arraysize(a->buffers)) nb = SDL_arraysize(a->buffers);
  size_t na = 0;
  for (size_t i = 0; i < nb; i++) {
    a->buffers[i] = desc->vertex.buffers[i];
    size_t n = desc->vertex.buffers[i].attributeCount;
    if (n > SDL_arraysize(a->attrs) - na) n = SDL_arraysize(a->attrs) - na;
    if (n > 0) SDL_memcpy(&a->attrs[na], desc->vertex.buffers[i].attributes, n * sizeof a->attrs[0]);
    a->buffers[i].attributes = n > 0 ? &a->attrs[na] : NULL;
    a->buffers[i].attributeCount = n;
    na += n;
  }
  a->desc.vertex.buffers = nb > 0 ? a->buffers : NULL;
  a->fragment = *desc->fragment;
  a->fragment.entryPoint = sv(a->fragmentEntry);
  size_t nt = desc->fragment->targetCount;
  if (nt > WEBSDL_MAX_TARGETS) nt = WEBSDL_MAX_TARGETS;
  for (size_t i = 0; i < nt; i++) {
    a->targets[i] = desc->fragment->targets[i];
    if (desc->fragment->targets[i].blend != NULL) {
      a->blends[i] = *desc->fragment->targets[i].blend;
      a->targets[i].blend = &a->blends[i];
    }
  }
  a->fragment.targets = nt > 0 ? a->targets : NULL;
  a->fragment.targetCount = nt;
  a->desc.fragment = &a->fragment;
  if (desc->depthStencil != NULL) {
    a->depth = *desc->depthStencil;
    a->desc.depthStencil = &a->depth;
  }
  p->ask = a;
  if (s_laterLast != NULL) {
    s_laterLast->later = p;
  } else {
    s_laterFirst = p;
  }
  s_laterLast = p;
  timing("pipeline %d kept to be handed over after the one with the browser", p->number);
  return true;
}

/* A pipeline made in the background has come, or failed. One released
   while it was on its way is let go of here. */
static void pipelineMade(WGPUCreatePipelineAsyncStatus status, WGPURenderPipeline pipeline,
                         WGPUStringView message, void *u1, void *u2) {
  SDL_GPUGraphicsPipeline *p = u1;
  (void)u2;
  if (p == NULL) return;
  double now = emscripten_get_now();
  double took = now - p->askedAt;
  p->waiting = false;
  if (p->oneAtATime && s_oneWithBrowser) {
    /* The next, once the page has had about a frame: the browser's thread
       that built this one is the one the page's WebGL waits on. */
    s_oneWithBrowser = false;
    if (s_laterFirst != NULL && !s_nextDue) {
      s_nextDue = true;
      emscripten_set_timeout(askNextLater, WEBSDL_ONE_AT_A_TIME_GAP_MS, NULL);
    }
  }
  p->pipeline = pipeline;
  s_background.waiting--;
  s_background.lastMadeMs = now;
  if (took > s_background.longestMs) s_background.longestMs = took;
  if (status == WGPUCreatePipelineAsyncStatus_Success && pipeline != NULL) {
    s_background.made++;
  } else {
    s_background.failed++;
    if (p->error != NULL) {
      p->error->failed = true;
      SDL_snprintf(p->error->message, sizeof p->error->message, "%.*s",
                   (int)(message.length == WGPU_STRLEN ? SDL_strlen(message.data)
                                                       : message.length),
                   message.data ? message.data : "");
    }
    /* The first failure is named; the rest, most often the same, are
       counted (webSdlGpuBackgroundPipelines). */
    if (status != WGPUCreatePipelineAsyncStatus_CallbackCancelled && s_background.failed == 1) {
      SDL_LogError(SDL_LOG_CATEGORY_GPU,
                   "sdl_gpu_web: a graphics pipeline made in the background failed "
                   "(status %d): %.*s",
                   (int)status,
                   (int)(message.length == WGPU_STRLEN ? SDL_strlen(message.data)
                                                       : message.length),
                   message.data ? message.data : "");
    }
  }
  timing("pipeline %d %s by the browser %.0f ms after it was handed over (%d of %d come)",
         p->number,
         status == WGPUCreatePipelineAsyncStatus_Success && pipeline != NULL ? "built"
                                                                              : "refused",
         took, s_background.made + s_background.failed, s_background.asked);
  if (p->released) freePipeline(p);
}

SDL_GPUGraphicsPipeline *SDL_CreateGPUGraphicsPipeline(
    SDL_GPUDevice *device, const SDL_GPUGraphicsPipelineCreateInfo *createinfo) {
  if (device == NULL || createinfo == NULL) {
    SDL_InvalidParamError(device == NULL ? "device" : "createinfo");
    return NULL;
  }
  if (deviceLost(device)) {
    failLost();
    return NULL;
  }
  const SDL_GPUGraphicsPipelineCreateInfo *ci = createinfo;
  if (ci->vertex_shader == NULL || ci->fragment_shader == NULL) {
    SDL_SetError("A graphics pipeline needs a vertex and a fragment shader");
    return NULL;
  }
  if (cellFailed(ci->vertex_shader->error) || cellFailed(ci->fragment_shader->error)) {
    const ErrorCell *e = cellFailed(ci->vertex_shader->error) ? ci->vertex_shader->error
                                                               : ci->fragment_shader->error;
    SDL_SetError("WebGPU refused the pipeline's %s shader: %s",
                 e == ci->vertex_shader->error ? "vertex" : "fragment", e->message);
    return NULL;
  }
  if (ci->vertex_shader->stage != SDL_GPU_SHADERSTAGE_VERTEX ||
      ci->fragment_shader->stage != SDL_GPU_SHADERSTAGE_FRAGMENT) {
    SDL_SetError("The pipeline's shaders are of the wrong stages");
    return NULL;
  }
  if (ci->target_info.num_color_targets > WEBSDL_MAX_TARGETS ||
      ci->vertex_input_state.num_vertex_buffers > 8 ||
      ci->vertex_input_state.num_vertex_attributes > 16) {
    SDL_SetError("Too many colour targets, vertex buffers or attributes");
    return NULL;
  }
  if (ci->primitive_type == SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP ||
      ci->primitive_type == SDL_GPU_PRIMITIVETYPE_LINESTRIP) {
    /* WebGPU needs the index size of a strip when the pipeline is made. */
  }
  if (ci->rasterizer_state.fill_mode == SDL_GPU_FILLMODE_LINE) {
    SDL_SetError("WebGPU has no line fill mode");
    return NULL;
  }

  SDL_GPUGraphicsPipeline *p = SDL_calloc(1, sizeof *p);
  if (p == NULL) return NULL;
  p->device = device;
  p->numColorTargets = ci->target_info.num_color_targets;
  SDL_memcpy(p->slots[0], ci->vertex_shader->slots, sizeof p->slots[0]);
  SDL_memcpy(p->slots[1], ci->fragment_shader->slots, sizeof p->slots[1]);
  p->layout[0] = ci->vertex_shader->layout ? ci->vertex_shader->layout : device->emptyLayout;
  p->layout[1] = ci->fragment_shader->layout ? ci->fragment_shader->layout
                                             : device->emptyLayout;
  wgpuBindGroupLayoutAddRef(p->layout[0]);
  wgpuBindGroupLayoutAddRef(p->layout[1]);

  WGPUBindGroupLayout groups[4] = {p->layout[0], device->uniformLayout[0], p->layout[1],
                                   device->uniformLayout[1]};
  WGPUPipelineLayoutDescriptor layoutDesc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  layoutDesc.bindGroupLayoutCount = 4;
  layoutDesc.bindGroupLayouts = groups;
  WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(device->device, &layoutDesc);

  /* Vertex buffers and their attributes. */
  WGPUVertexBufferLayout buffers[8];
  WGPUVertexAttribute attrs[16];
  Uint32 nb = ci->vertex_input_state.num_vertex_buffers;
  Uint32 maxSlot = 0;
  for (Uint32 i = 0; i < nb; i++) {
    const SDL_GPUVertexBufferDescription *d = &ci->vertex_input_state.vertex_buffer_descriptions[i];
    if (d->slot + 1 > maxSlot) maxSlot = d->slot + 1;
  }
  if (maxSlot > 8) maxSlot = 8;
  for (Uint32 s = 0; s < maxSlot; s++) {
    WGPUVertexBufferLayout l = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    l.stepMode = WGPUVertexStepMode_Undefined; /* a slot left empty */
    buffers[s] = l;
  }
  for (Uint32 i = 0; i < nb; i++) {
    const SDL_GPUVertexBufferDescription *d = &ci->vertex_input_state.vertex_buffer_descriptions[i];
    if (d->slot >= 8) continue;
    buffers[d->slot].arrayStride = d->pitch;
    buffers[d->slot].stepMode = d->input_rate == SDL_GPU_VERTEXINPUTRATE_INSTANCE
                                    ? WGPUVertexStepMode_Instance
                                    : WGPUVertexStepMode_Vertex;
  }
  /* Attributes grouped by buffer, each buffer's in one run. */
  Uint32 na = 0;
  for (Uint32 s = 0; s < maxSlot; s++) {
    Uint32 first = na;
    for (Uint32 i = 0; i < ci->vertex_input_state.num_vertex_attributes; i++) {
      const SDL_GPUVertexAttribute *a = &ci->vertex_input_state.vertex_attributes[i];
      if (a->buffer_slot != s) continue;
      WGPUVertexAttribute w = WGPU_VERTEX_ATTRIBUTE_INIT;
      w.format = vertexFormatOf(a->format);
      w.offset = a->offset;
      w.shaderLocation = a->location;
      attrs[na++] = w;
    }
    buffers[s].attributeCount = na - first;
    buffers[s].attributes = na > first ? &attrs[first] : NULL;
  }

  WGPUColorTargetState targets[WEBSDL_MAX_TARGETS];
  WGPUBlendState blends[WEBSDL_MAX_TARGETS];
  for (Uint32 i = 0; i < p->numColorTargets; i++) {
    const SDL_GPUColorTargetDescription *d = &ci->target_info.color_target_descriptions[i];
    WGPUColorTargetState t = WGPU_COLOR_TARGET_STATE_INIT;
    FormatInfo fi = formatInfo(d->format);
    t.format = fi.format;
    const SDL_GPUColorTargetBlendState *b = &d->blend_state;
    t.writeMask = b->enable_color_write_mask ? (WGPUColorWriteMask)b->color_write_mask
                                             : WGPUColorWriteMask_All;
    if (b->enable_blend) {
      blends[i].color.srcFactor = blendFactorOf(b->src_color_blendfactor);
      blends[i].color.dstFactor = blendFactorOf(b->dst_color_blendfactor);
      blends[i].color.operation = blendOpOf(b->color_blend_op);
      blends[i].alpha.srcFactor = blendFactorOf(b->src_alpha_blendfactor);
      blends[i].alpha.dstFactor = blendFactorOf(b->dst_alpha_blendfactor);
      blends[i].alpha.operation = blendOpOf(b->alpha_blend_op);
      t.blend = &blends[i];
    }
    targets[i] = t;
  }

  WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
  fragment.module = ci->fragment_shader->module;
  fragment.entryPoint = sv(ci->fragment_shader->entry);
  fragment.targetCount = p->numColorTargets;
  fragment.targets = targets;

  WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
  WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  desc.label = sv(SDL_GetStringProperty(ci->props,
                                        SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_NAME_STRING,
                                        NULL));
  desc.layout = layout;
  desc.vertex.module = ci->vertex_shader->module;
  desc.vertex.entryPoint = sv(ci->vertex_shader->entry);
  desc.vertex.bufferCount = maxSlot;
  desc.vertex.buffers = maxSlot > 0 ? buffers : NULL;
  switch (ci->primitive_type) {
  case SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP:
    desc.primitive.topology = WGPUPrimitiveTopology_TriangleStrip;
    break;
  case SDL_GPU_PRIMITIVETYPE_LINELIST: desc.primitive.topology = WGPUPrimitiveTopology_LineList; break;
  case SDL_GPU_PRIMITIVETYPE_LINESTRIP:
    desc.primitive.topology = WGPUPrimitiveTopology_LineStrip;
    break;
  case SDL_GPU_PRIMITIVETYPE_POINTLIST:
    desc.primitive.topology = WGPUPrimitiveTopology_PointList;
    break;
  default: desc.primitive.topology = WGPUPrimitiveTopology_TriangleList; break;
  }
  desc.primitive.frontFace = ci->rasterizer_state.front_face == SDL_GPU_FRONTFACE_CLOCKWISE
                                 ? WGPUFrontFace_CW
                                 : WGPUFrontFace_CCW;
  desc.primitive.cullMode = ci->rasterizer_state.cull_mode == SDL_GPU_CULLMODE_FRONT
                                ? WGPUCullMode_Front
                            : ci->rasterizer_state.cull_mode == SDL_GPU_CULLMODE_BACK
                                ? WGPUCullMode_Back
                                : WGPUCullMode_None;
  desc.primitive.unclippedDepth =
      !ci->rasterizer_state.enable_depth_clip && device->depthClipControl;
  if (ci->target_info.has_depth_stencil_target) {
    FormatInfo fi = formatInfo(ci->target_info.depth_stencil_format);
    depth.format = fi.format;
    if (ci->depth_stencil_state.enable_depth_test) {
      depth.depthCompare = compareOf(ci->depth_stencil_state.compare_op);
      depth.depthWriteEnabled = ci->depth_stencil_state.enable_depth_write
                                    ? WGPUOptionalBool_True
                                    : WGPUOptionalBool_False;
    } else {
      depth.depthCompare = WGPUCompareFunction_Always;
      depth.depthWriteEnabled = WGPUOptionalBool_False;
    }
    if (ci->depth_stencil_state.enable_stencil_test && fi.stencil) {
      depth.stencilFront = stencilFaceOf(&ci->depth_stencil_state.front_stencil_state);
      depth.stencilBack = stencilFaceOf(&ci->depth_stencil_state.back_stencil_state);
      depth.stencilReadMask = ci->depth_stencil_state.compare_mask;
      depth.stencilWriteMask = ci->depth_stencil_state.write_mask;
    } else {
      depth.stencilReadMask = 0;
      depth.stencilWriteMask = 0;
    }
    if (ci->rasterizer_state.enable_depth_bias) {
      /* WebGPU's constant bias is a whole number (an i32 in its
         descriptor): rounded to the nearest, as SDL's Direct3D 12 driver
         rounds it. Vulkan and Metal take the fraction as it is. */
      depth.depthBias = (int32_t)SDL_lroundf(ci->rasterizer_state.depth_bias_constant_factor);
      depth.depthBiasSlopeScale = ci->rasterizer_state.depth_bias_slope_factor;
      depth.depthBiasClamp = ci->rasterizer_state.depth_bias_clamp;
    }
    desc.depthStencil = &depth;
  }
  desc.multisample.count = sampleCountOf(ci->multisample_state.sample_count);
  desc.multisample.mask = ci->multisample_state.enable_mask
                              ? ci->multisample_state.sample_mask
                              : 0xFFFFFFFFu;
  desc.multisample.alphaToCoverageEnabled = ci->multisample_state.enable_alpha_to_coverage;
  desc.fragment = &fragment;

  p->error = cellNew("graphics pipeline");
  if (device->pipelinesInBackground) {
    /* The browser builds it in the background and answers in
       pipelineMade; the handle is the caller's at once. One at a time,
       it waits its turn with its description kept. */
    p->waiting = true;
    if (s_background.waiting == 0) s_background.firstAskedMs = emscripten_get_now();
    s_background.asked++;
    p->number = s_background.asked;
    s_background.waiting++;
    p->oneAtATime = device->pipelinesOneAtATime;
    if (!device->pipelinesOneAtATime) {
      askBrowser(p, device->device, &desc);
    } else if (!s_oneWithBrowser && s_laterFirst == NULL && !s_nextDue) {
      s_oneWithBrowser = true;
      askBrowser(p, device->device, &desc);
    } else if (!askLater(p, device->device, &desc)) {
      s_background.asked--;
      s_background.waiting--;
      wgpuPipelineLayoutRelease(layout);
      wgpuBindGroupLayoutRelease(p->layout[0]);
      wgpuBindGroupLayoutRelease(p->layout[1]);
      cellDrop(p->error);
      SDL_free(p);
      SDL_OutOfMemory();
      return NULL;
    }
    wgpuPipelineLayoutRelease(layout);
    return p;
  }
  scopeBegin(device);
  p->pipeline = wgpuDeviceCreateRenderPipeline(device->device, &desc);
  scopeEnd(device, p->error);
  wgpuPipelineLayoutRelease(layout);
  if (p->pipeline == NULL) {
    wgpuBindGroupLayoutRelease(p->layout[0]);
    wgpuBindGroupLayoutRelease(p->layout[1]);
    cellDrop(p->error);
    SDL_free(p);
    SDL_SetError("WebGPU could not make the pipeline");
    return NULL;
  }
  return p;
}

static void releasePipelineNow(SDL_GPUGraphicsPipeline *p) {
  wgpuBindGroupLayoutRelease(p->layout[0]);
  wgpuBindGroupLayoutRelease(p->layout[1]);
  p->layout[0] = p->layout[1] = NULL;
  if (p->waiting) {
    /* Let go of when the browser's answer comes. */
    p->released = true;
    return;
  }
  freePipeline(p);
}

void SDL_ReleaseGPUGraphicsPipeline(SDL_GPUDevice *device,
                                    SDL_GPUGraphicsPipeline *graphics_pipeline) {
  if (device == NULL || graphics_pipeline == NULL) return;
  if (device->openCommandBuffers > 0) {
    graphics_pipeline->nextLater = device->destroyLaterPipelines;
    device->destroyLaterPipelines = graphics_pipeline;
    return;
  }
  releasePipelineNow(graphics_pipeline);
}

/* ------------------------------------------------------------------ */
/* Command buffers                                                      */
/* ------------------------------------------------------------------ */

SDL_GPUCommandBuffer *SDL_AcquireGPUCommandBuffer(SDL_GPUDevice *device) {
  if (device == NULL) {
    SDL_InvalidParamError("device");
    return NULL;
  }
  if (deviceLost(device)) {
    failLost();
    return NULL;
  }
  if (webGpuRefused(device->refusal)) {
    failRefused(device);
    return NULL;
  }
  SDL_GPUCommandBuffer *c = device->freeCommandBuffers;
  if (c != NULL) {
    device->freeCommandBuffers = c->nextFree;
  } else {
    c = SDL_calloc(1, sizeof *c);
    if (c == NULL) return NULL;
    device->commandBuffersMade++;
  }
  c->device = device;
  c->renderPassHandle.cmd = c;
  c->copyPassHandle.cmd = c;
  c->numOps = 0;
  c->numDownloads = 0;
  c->failed = false;
  c->encoder = NULL;
  c->encoderUsed = false;
  c->block = NULL;
  c->usedBlocks = NULL;
  c->pass = NULL;
  c->inCopyPass = false;
  c->pipeline = NULL;
  c->passDepth = NULL;
  SDL_zeroa(c->binds);
  for (int s = 0; s < 2; s++) {
    c->uniformsDirty[s] = false;
    for (int i = 0; i < WEBSDL_UNIFORM_SLOTS; i++) {
      c->uniforms[s][i].size = 0;
      c->uniforms[s][i].dirty = false;
      c->uniforms[s][i].offset = 0;
    }
  }
  device->openCommandBuffers++;
  return c;
}

static WGPUCommandEncoder encoderOf(SDL_GPUCommandBuffer *c) {
  if (c->encoder == NULL) {
    c->encoder = wgpuDeviceCreateCommandEncoder(c->device->device, NULL);
    c->encoderUsed = false;
  }
  return c->encoder;
}

static Op *opAdd(SDL_GPUCommandBuffer *c) {
  if (c->numOps == c->capOps) {
    int cap = c->capOps ? c->capOps * 2 : 16;
    Op *ops = SDL_realloc(c->ops, (size_t)cap * sizeof *ops);
    if (ops == NULL) return NULL;
    c->ops = ops;
    c->capOps = cap;
  }
  Op *op = &c->ops[c->numOps++];
  SDL_zerop(op);
  return op;
}

/* Ends the recorded run of work here, so what comes next goes after it. */
static void encoderCut(SDL_GPUCommandBuffer *c) {
  if (c->encoder == NULL) return;
  if (!c->encoderUsed) return;
  Op *op = opAdd(c);
  WGPUCommandBuffer done = wgpuCommandEncoderFinish(c->encoder, NULL);
  wgpuCommandEncoderRelease(c->encoder);
  c->encoder = NULL;
  c->encoderUsed = false;
  if (op == NULL) {
    wgpuCommandBufferRelease(done);
    c->failed = true;
    return;
  }
  op->kind = OP_ENCODED;
  op->commands = done;
}

static void blockReturn(SDL_GPUDevice *d, UniformBlock *b) {
  b->used = 0;
  b->next = d->freeBlocks;
  d->freeBlocks = b;
}

static UniformBlock *blockTake(SDL_GPUCommandBuffer *c) {
  SDL_GPUDevice *d = c->device;
  UniformBlock *b = d->freeBlocks;
  if (b != NULL) {
    d->freeBlocks = b->next;
  } else {
    b = SDL_calloc(1, sizeof *b);
    if (b == NULL) return NULL;
    b->staging = SDL_malloc(WEBSDL_UNIFORM_BLOCK);
    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.label = sv("SDL uniform block");
    desc.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    desc.size = WEBSDL_UNIFORM_BLOCK;
    b->buffer = wgpuDeviceCreateBuffer(d->device, &desc);
    for (int s = 0; s < 2 && b->buffer != NULL; s++) {
      WGPUBindGroupEntry entries[WEBSDL_UNIFORM_SLOTS];
      for (int i = 0; i < WEBSDL_UNIFORM_SLOTS; i++) {
        WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
        e.binding = (uint32_t)i;
        e.buffer = b->buffer;
        e.offset = 0;
        e.size = WEBSDL_UNIFORM_WINDOW;
        entries[i] = e;
      }
      WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
      gd.layout = d->uniformLayout[s];
      gd.entryCount = WEBSDL_UNIFORM_SLOTS;
      gd.entries = entries;
      b->group[s] = wgpuDeviceCreateBindGroup(d->device, &gd);
    }
    if (b->staging == NULL || b->buffer == NULL || b->group[0] == NULL ||
        b->group[1] == NULL) {
      for (int s = 0; s < 2; s++) {
        if (b->group[s] != NULL) wgpuBindGroupRelease(b->group[s]);
      }
      if (b->buffer != NULL) wgpuBufferRelease(b->buffer);
      SDL_free(b->staging);
      SDL_free(b);
      return NULL;
    }
    d->blocksMade++;
  }
  b->used = 0;
  b->next = c->usedBlocks;
  c->usedBlocks = b;
  return b;
}

static void downloadsStart(SDL_GPUCommandBuffer *c, SDL_GPUFence *fence);
static bool mirrorStart(SDL_GPUDevice *d, struct SDL_GPUTexture *t);

/* Hands the recorded work to the queue in order; with the device lost, or
   refusing work, lets go of it unsent. */
static bool commandBufferRun(SDL_GPUCommandBuffer *c, SDL_GPUFence *fence) {
  SDL_GPUDevice *d = c->device;
  bool lost = deviceLost(d) || webGpuRefused(d->refusal);
  if (c->pass != NULL) {
    wgpuRenderPassEncoderEnd(c->pass);
    wgpuRenderPassEncoderRelease(c->pass);
    c->pass = NULL;
  }
  if (!lost) {
    for (UniformBlock *b = c->usedBlocks; b != NULL; b = b->next) {
      if (b->used > 0) wgpuQueueWriteBuffer(d->queue, b->buffer, 0, b->staging, b->used);
    }
  }
  if (c->encoder != NULL && c->encoderUsed) encoderCut(c);
  WGPUCommandBuffer batch[32];
  int nb = 0;
  for (int i = 0; i < c->numOps; i++) {
    Op *op = &c->ops[i];
    if (op->kind == OP_ENCODED) {
      if (nb == 32) {
        if (!lost) wgpuQueueSubmit(d->queue, (size_t)nb, batch);
        for (int k = 0; k < nb; k++) wgpuCommandBufferRelease(batch[k]);
        nb = 0;
      }
      batch[nb++] = op->commands;
      continue;
    }
    if (nb > 0) {
      if (!lost) wgpuQueueSubmit(d->queue, (size_t)nb, batch);
      for (int k = 0; k < nb; k++) wgpuCommandBufferRelease(batch[k]);
      nb = 0;
    }
    if (op->kind == OP_MIRROR) {
      /* After the pass, before the work recorded after it. */
      if (!lost && op->mirrorOf->mirrorWanted) mirrorStart(d, op->mirrorOf);
      continue;
    }
    if (op->kind == OP_WRITE_BUFFER) {
      if (!lost) {
        wgpuQueueWriteBuffer(d->queue, op->buffer, op->offset,
                             op->block->data + op->srcOffset, op->size);
      }
      wgpuBufferRelease(op->buffer);
    } else {
      if (!lost) {
        wgpuQueueWriteTexture(d->queue, &op->dst, op->block->data + op->srcOffset,
                              op->size, &op->layout, &op->extent);
      }
      wgpuTextureRelease(op->dst.texture);
    }
    op->block->pending--;
    blockSettle(op->block);
  }
  if (nb > 0) {
    if (!lost) wgpuQueueSubmit(d->queue, (size_t)nb, batch);
    for (int k = 0; k < nb; k++) wgpuCommandBufferRelease(batch[k]);
  }
  c->numOps = 0;
  if (c->encoder != NULL) {
    wgpuCommandEncoderRelease(c->encoder);
    c->encoder = NULL;
  }
  while (c->usedBlocks != NULL) {
    UniformBlock *b = c->usedBlocks;
    c->usedBlocks = b->next;
    blockReturn(d, b);
  }
  c->block = NULL;
  downloadsStart(c, lost ? NULL : fence);
  return !lost && !c->failed;
}

static void commandBufferFree(SDL_GPUCommandBuffer *c) {
  SDL_GPUDevice *d = c->device;
  c->nextFree = d->freeCommandBuffers;
  d->freeCommandBuffers = c;
  if (d->openCommandBuffers > 0) d->openCommandBuffers--;
  destroyLaterIfIdle(d);
}

static void onWorkDone(WGPUQueueWorkDoneStatus status, WGPUStringView message, void *u1,
                       void *u2);

static void fenceSettle(SDL_GPUFence *f) {
  if (f->outstanding == 0 && f->userRefs == 0) SDL_free(f);
}

/* An error scope around a submit has been answered: a validation or
   out-of-memory error in the work marks the device's record refused, so it
   takes no more work, and marks the submit's fence failed, if it has one,
   so waiting on it says so rather than the downloads handing back what the
   transfer buffer held before. */
static void onSubmitScope(WGPUPopErrorScopeStatus status, WGPUErrorType type,
                          WGPUStringView message, void *u1, void *u2) {
  SDL_GPUFence *f = u1;
  WebGpuRefusal *refusal = u2;
  bool error = status == WGPUPopErrorScopeStatus_Success && type != WGPUErrorType_NoError;
  int len = 0;
  if (error) {
    len = (int)(message.data == NULL               ? 0
                : message.length == WGPU_STRLEN ? SDL_strlen(message.data)
                                                : message.length);
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "sdl_gpu_web: submitted work failed (%s): %.*s",
                 type == WGPUErrorType_OutOfMemory ? "out of memory" : "error", len,
                 message.data ? message.data : "");
  }
  webGpuRefusalAnswer(refusal, error, message.data, (size_t)len);
  if (f == NULL) return;
  if (error) {
    if (!f->failed) {
      SDL_snprintf(f->why, sizeof f->why, "%.*s", len, message.data ? message.data : "");
    }
    f->failed = true;
  }
  f->outstanding--;
  fenceSettle(f);
}

static SDL_GPUFence *submitWithFence(SDL_GPUCommandBuffer *c, bool wantFence, bool *okOut) {
  SDL_GPUDevice *d = c->device;
  SDL_GPUFence *f = NULL;
  if (wantFence || c->numDownloads > 0) {
    f = SDL_calloc(1, sizeof *f);
    if (f != NULL) {
      f->userRefs = wantFence ? 1 : 0;
      f->outstanding = 1;
    }
  }
  /* Errors from the work handed to the queue land on the device's record,
     and on the fence. A frame's submits have no fence, and the browser
     turning one away says nothing of it otherwise. */
  bool scoped = !deviceLost(d) && !webGpuRefused(d->refusal);
  if (scoped) {
    wgpuDevicePushErrorScope(d->device, WGPUErrorFilter_OutOfMemory);
    wgpuDevicePushErrorScope(d->device, WGPUErrorFilter_Validation);
  }
  bool ok = commandBufferRun(c, f);
  commandBufferFree(c);
  if (scoped) {
    for (int i = 0; i < 2; i++) {
      WGPUPopErrorScopeCallbackInfo info = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
      info.mode = WGPUCallbackMode_AllowSpontaneous;
      info.callback = onSubmitScope;
      info.userdata1 = f;
      info.userdata2 = webGpuRefusalHold(d->refusal);
      if (f != NULL) f->outstanding++;
      wgpuDevicePopErrorScope(d->device, info);
    }
  }
  if (f != NULL) {
    if (ok) {
      WGPUQueueWorkDoneCallbackInfo info = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
      info.mode = WGPUCallbackMode_AllowSpontaneous;
      info.callback = onWorkDone;
      info.userdata1 = f;
      wgpuQueueOnSubmittedWorkDone(d->queue, info);
    } else {
      f->failed = true;
      f->outstanding--;
    }
  }
  *okOut = ok;
  if (!ok) {
    if (deviceLost(d)) {
      failLost();
    } else if (webGpuRefused(d->refusal)) {
      failRefused(d);
    } else {
      SDL_SetError("The command buffer could not be recorded in full");
    }
    if (f != NULL) {
      f->userRefs = 0;
      fenceSettle(f);
    }
    return NULL;
  }
  if (f != NULL && !wantFence) {
    fenceSettle(f);
    return NULL;
  }
  return f;
}

bool SDL_SubmitGPUCommandBuffer(SDL_GPUCommandBuffer *command_buffer) {
  bool ok = false;
  if (command_buffer == NULL) return SDL_InvalidParamError("command_buffer");
  submitWithFence(command_buffer, false, &ok);
  return ok;
}

SDL_GPUFence *SDL_SubmitGPUCommandBufferAndAcquireFence(
    SDL_GPUCommandBuffer *command_buffer) {
  bool ok = false;
  if (command_buffer == NULL) {
    SDL_InvalidParamError("command_buffer");
    return NULL;
  }
  return submitWithFence(command_buffer, true, &ok);
}

bool SDL_CancelGPUCommandBuffer(SDL_GPUCommandBuffer *command_buffer) {
  if (command_buffer == NULL) return SDL_InvalidParamError("command_buffer");
  SDL_GPUCommandBuffer *c = command_buffer;
  if (c->pass != NULL) {
    wgpuRenderPassEncoderEnd(c->pass);
    wgpuRenderPassEncoderRelease(c->pass);
    c->pass = NULL;
  }
  if (c->encoder != NULL) {
    wgpuCommandEncoderRelease(c->encoder);
    c->encoder = NULL;
  }
  for (int i = 0; i < c->numOps; i++) {
    Op *op = &c->ops[i];
    if (op->kind == OP_ENCODED) {
      wgpuCommandBufferRelease(op->commands);
      continue;
    }
    if (op->kind == OP_MIRROR) continue;
    if (op->kind == OP_WRITE_BUFFER) wgpuBufferRelease(op->buffer);
    if (op->kind == OP_WRITE_TEXTURE) wgpuTextureRelease(op->dst.texture);
    op->block->pending--;
    blockSettle(op->block);
  }
  c->numOps = 0;
  for (int i = 0; i < c->numDownloads; i++) {
    Download *dl = &c->downloads[i];
    wgpuBufferRelease(dl->readback);
    dl->block->pending--;
    blockSettle(dl->block);
  }
  c->numDownloads = 0;
  while (c->usedBlocks != NULL) {
    UniformBlock *b = c->usedBlocks;
    c->usedBlocks = b->next;
    blockReturn(c->device, b);
  }
  c->block = NULL;
  commandBufferFree(c);
  return true;
}

void SDL_InsertGPUDebugLabel(SDL_GPUCommandBuffer *command_buffer, const char *text) {
  if (command_buffer == NULL || text == NULL) return;
  if (command_buffer->pass != NULL) {
    wgpuRenderPassEncoderInsertDebugMarker(command_buffer->pass, sv(text));
  } else {
    wgpuCommandEncoderInsertDebugMarker(encoderOf(command_buffer), sv(text));
  }
}

void SDL_PushGPUDebugGroup(SDL_GPUCommandBuffer *command_buffer, const char *name) {
  if (command_buffer == NULL || name == NULL) return;
  if (command_buffer->pass != NULL) {
    wgpuRenderPassEncoderPushDebugGroup(command_buffer->pass, sv(name));
  } else {
    wgpuCommandEncoderPushDebugGroup(encoderOf(command_buffer), sv(name));
  }
}

void SDL_PopGPUDebugGroup(SDL_GPUCommandBuffer *command_buffer) {
  if (command_buffer == NULL) return;
  if (command_buffer->pass != NULL) {
    wgpuRenderPassEncoderPopDebugGroup(command_buffer->pass);
  } else if (command_buffer->encoder != NULL) {
    wgpuCommandEncoderPopDebugGroup(command_buffer->encoder);
  }
}

/* ------------------------------------------------------------------ */
/* Uniforms                                                             */
/* ------------------------------------------------------------------ */

static void pushUniform(SDL_GPUCommandBuffer *c, int stage, Uint32 slot, const void *data,
                        Uint32 length) {
  if (c == NULL || data == NULL) return;
  if (slot >= WEBSDL_UNIFORM_SLOTS) {
    SDL_SetError("Uniform slot %u is past the last (%d)", (unsigned)slot,
                 WEBSDL_UNIFORM_SLOTS - 1);
    return;
  }
  if (length > WEBSDL_UNIFORM_WINDOW) {
    SDL_SetError("Uniform data of %u bytes is more than the %u a slot holds",
                 (unsigned)length, (unsigned)WEBSDL_UNIFORM_WINDOW);
    return;
  }
  UniformSlot *u = &c->uniforms[stage][slot];
  if (u->capacity < length) {
    Uint8 *grown = SDL_realloc(u->data, length);
    if (grown == NULL) {
      SDL_OutOfMemory();
      return;
    }
    u->data = grown;
    u->capacity = length;
  }
  SDL_memcpy(u->data, data, length);
  u->size = length;
  u->dirty = true;
  c->uniformsDirty[stage] = true;
}

void SDL_PushGPUVertexUniformData(SDL_GPUCommandBuffer *command_buffer, Uint32 slot_index,
                                  const void *data, Uint32 length) {
  pushUniform(command_buffer, 0, slot_index, data, length);
}

void SDL_PushGPUFragmentUniformData(SDL_GPUCommandBuffer *command_buffer,
                                    Uint32 slot_index, const void *data, Uint32 length) {
  pushUniform(command_buffer, 1, slot_index, data, length);
}

void SDL_PushGPUComputeUniformData(SDL_GPUCommandBuffer *command_buffer, Uint32 slot_index,
                                   const void *data, Uint32 length) {
  (void)command_buffer;
  (void)slot_index;
  (void)data;
  (void)length;
  SDL_SetError("Compute is not available in the web GPU layer");
}

/* Copies the stage's changed uniform data into the command buffer's block
   and binds it for the next draw. */
static bool uniformsBind(SDL_GPUCommandBuffer *c, int stage, bool force) {
  if (!c->uniformsDirty[stage] && !force) return true;
  Uint32 need = 0;
  for (int i = 0; i < WEBSDL_UNIFORM_SLOTS; i++) {
    UniformSlot *u = &c->uniforms[stage][i];
    if (u->dirty) need += alignUp(u->size, WEBSDL_UNIFORM_ALIGN);
  }
  if (c->block == NULL ||
      c->block->used + need > WEBSDL_UNIFORM_BLOCK - WEBSDL_UNIFORM_WINDOW) {
    c->block = blockTake(c);
    if (c->block == NULL) {
      c->failed = true;
      return SDL_SetError("No memory for uniform data");
    }
    /* Every slot's data goes into the new block. */
    for (int s = 0; s < 2; s++) {
      for (int i = 0; i < WEBSDL_UNIFORM_SLOTS; i++) {
        if (c->uniforms[s][i].size > 0) c->uniforms[s][i].dirty = true;
        c->uniforms[s][i].offset = 0;
      }
      c->uniformsDirty[s] = true;
    }
  }
  UniformBlock *b = c->block;
  Uint32 offsets[WEBSDL_UNIFORM_SLOTS];
  for (int i = 0; i < WEBSDL_UNIFORM_SLOTS; i++) {
    UniformSlot *u = &c->uniforms[stage][i];
    if (u->dirty) {
      u->offset = b->used;
      SDL_memcpy(b->staging + b->used, u->data, u->size);
      b->used += alignUp(u->size, WEBSDL_UNIFORM_ALIGN);
      u->dirty = false;
    }
    offsets[i] = u->offset;
  }
  c->uniformsDirty[stage] = false;
  wgpuRenderPassEncoderSetBindGroup(c->pass, stage == 0 ? 1 : 3, b->group[stage],
                                    WEBSDL_UNIFORM_SLOTS, offsets);
  return true;
}

#if defined(WINBOLO_WEB_GPU_TESTS)
/* ------------------------------------------------------------------ */
/* Pass timing (test builds, webSdlGpuTestTiming)                       */
/* ------------------------------------------------------------------ */

/* Each render pass of a frame writes a timestamp as it begins and ends
   into the frame's query set; at the frame's end (webSdlGpuTimeFrame) the
   set is resolved and copied into a buffer the browser maps once the GPU
   is done, and each pass's time goes to the page as
   globalThis.wbGpuTime.rows, with the kind of pass it was in
   globalThis.wbGpuTime.kinds. A few frames' sets are in flight at once,
   so nothing waits; a frame that finds none free is not timed. */
#define TIME_SLOTS 8
#define TIME_PASSES 128
#define TIME_KIND 64

typedef struct TimeSlot {
  WGPUQuerySet queries;
  WGPUBuffer resolved;
  WGPUBuffer read;
  int passes;
  bool mapping;
  bool partial;          /* a pass of its frame went untimed */
  Uint32 frame;
  char kind[TIME_PASSES][TIME_KIND];
} TimeSlot;

static bool s_timing;          /* the page asked for pass times */
static bool s_skipMirrors;     /* the page asked for no float copies */
static SDL_GPUDevice *s_timeDevice;
static TimeSlot s_timeSlots[TIME_SLOTS];
static int s_timeNow = -1;     /* the slot this frame's passes go into */
static bool s_timeMissed;      /* a pass of this frame found no slot */
static Uint32 s_timeFrame;

EM_JS(void, timeKeepPass, (int frame, const char *kind, double ns), {
  var t = globalThis.wbGpuTime || (globalThis.wbGpuTime = {kinds: [], rows: [], mirrors: []});
  var k = UTF8ToString(kind);
  var i = t.kinds.indexOf(k);
  if (i < 0) { i = t.kinds.length; t.kinds.push(k); }
  if (!t.open || t.open.f !== frame) t.open = {f: frame, p: []};
  t.open.p.push([i, ns]);
});

EM_JS(void, timeKeepFrame, (int frame, double spanNs, int passes, int bad, int partial), {
  var t = globalThis.wbGpuTime || (globalThis.wbGpuTime = {kinds: [], rows: [], mirrors: []});
  var p = (t.open && t.open.f === frame) ? t.open.p : [];
  t.open = null;
  t.rows.push({f: frame, span: spanNs, n: passes, bad: bad, partial: partial, p: p,
               at: performance.now()});
});

EM_JS(void, timeKeepMirror, (int w, int h), {
  var t = globalThis.wbGpuTime || (globalThis.wbGpuTime = {kinds: [], rows: [], mirrors: []});
  t.mirrors.push({w: w, h: h, bytes: w * h * 4, at: performance.now()});
});

void webSdlGpuTestTiming(bool timing, bool skipMirrors) {
  s_timing = timing;
  s_skipMirrors = skipMirrors;
}

static bool timeDeviceIs(const SDL_GPUDevice *device) { return s_timeDevice == device; }

static void timeSlotsRelease(void) {
  for (int i = 0; i < TIME_SLOTS; i++) {
    TimeSlot *t = &s_timeSlots[i];
    if (t->queries) wgpuQuerySetRelease(t->queries);
    if (t->resolved) wgpuBufferRelease(t->resolved);
    if (t->read) wgpuBufferRelease(t->read);
    SDL_zerop(t);
  }
  s_timeNow = -1;
  s_timeDevice = NULL;
}

static bool timeSlotsMake(SDL_GPUDevice *d) {
  if (s_timeDevice == d) return true;
  if (s_timeDevice != NULL) return false;
  if (!wgpuDeviceHasFeature(d->device, WGPUFeatureName_TimestampQuery)) return false;
  for (int i = 0; i < TIME_SLOTS; i++) {
    TimeSlot *t = &s_timeSlots[i];
    WGPUQuerySetDescriptor qd = WGPU_QUERY_SET_DESCRIPTOR_INIT;
    qd.type = WGPUQueryType_Timestamp;
    qd.count = TIME_PASSES * 2;
    t->queries = wgpuDeviceCreateQuerySet(d->device, &qd);
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = TIME_PASSES * 2 * sizeof(Uint64);
    bd.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
    t->resolved = wgpuDeviceCreateBuffer(d->device, &bd);
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    t->read = wgpuDeviceCreateBuffer(d->device, &bd);
  }
  s_timeDevice = d;
  SDL_Log("sdl_gpu_web: timing each render pass with timestamp queries");
  return true;
}

/* The timestamp writes for a pass of kind beginning now, into out, or NULL
   when it is not timed. */
static const WGPUPassTimestampWrites *timeWrites(SDL_GPUDevice *d, const char *kind,
                                                 WGPUPassTimestampWrites *out) {
  if (!s_timing || !timeSlotsMake(d)) return NULL;
  if (s_timeNow < 0) {
    for (int i = 0; i < TIME_SLOTS; i++) {
      if (!s_timeSlots[i].mapping) {
        s_timeNow = i;
        s_timeSlots[i].passes = 0;
        s_timeSlots[i].partial = s_timeMissed;
        break;
      }
    }
  }
  if (s_timeNow < 0 || s_timeSlots[s_timeNow].passes >= TIME_PASSES) {
    s_timeMissed = true;
    if (s_timeNow >= 0) s_timeSlots[s_timeNow].partial = true;
    return NULL;
  }
  TimeSlot *t = &s_timeSlots[s_timeNow];
  int n = t->passes++;
  SDL_strlcpy(t->kind[n], kind, TIME_KIND);
  WGPUPassTimestampWrites init = WGPU_PASS_TIMESTAMP_WRITES_INIT;
  *out = init;
  out->querySet = t->queries;
  out->beginningOfPassWriteIndex = (Uint32)n * 2u;
  out->endOfPassWriteIndex = (Uint32)n * 2u + 1u;
  return out;
}

static void onTimesMapped(WGPUMapAsyncStatus status, WGPUStringView message, void *u1,
                          void *u2) {
  (void)message;
  (void)u2;
  TimeSlot *t = &s_timeSlots[(int)(intptr_t)u1];
  if (status == WGPUMapAsyncStatus_Success) {
    const Uint64 *q = wgpuBufferGetConstMappedRange(t->read, 0,
                                                    (size_t)t->passes * 2 * sizeof(Uint64));
    if (q != NULL) {
      Uint64 first = 0, last = 0;
      int bad = 0;
      for (int i = 0; i < t->passes; i++) {
        Uint64 b = q[i * 2], e = q[i * 2 + 1];
        if (b == 0 || e < b) {
          bad++;
          timeKeepPass((int)t->frame, t->kind[i], -1.0);
          continue;
        }
        if (first == 0 || b < first) first = b;
        if (e > last) last = e;
        timeKeepPass((int)t->frame, t->kind[i], (double)(e - b));
      }
      timeKeepFrame((int)t->frame, first != 0 ? (double)(last - first) : -1.0, t->passes,
                    bad, t->partial ? 1 : 0);
    }
    wgpuBufferUnmap(t->read);
  }
  t->mapping = false;
}

void webSdlGpuTimeFrame(SDL_GPUDevice *d) {
  s_timeFrame++;
  if (!s_timing || d == NULL || s_timeDevice != d || deviceLost(d)) return;
  s_timeMissed = false;
  if (s_timeNow < 0) return;
  TimeSlot *t = &s_timeSlots[s_timeNow];
  if (t->passes == 0) return;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(d->device, NULL);
  wgpuCommandEncoderResolveQuerySet(enc, t->queries, 0, (Uint32)t->passes * 2u, t->resolved,
                                    0);
  wgpuCommandEncoderCopyBufferToBuffer(enc, t->resolved, 0, t->read, 0,
                                       (Uint64)t->passes * 2u * sizeof(Uint64));
  WGPUCommandBuffer cmds = wgpuCommandEncoderFinish(enc, NULL);
  wgpuCommandEncoderRelease(enc);
  wgpuQueueSubmit(d->queue, 1, &cmds);
  wgpuCommandBufferRelease(cmds);
  t->mapping = true;
  t->frame = s_timeFrame;
  WGPUBufferMapCallbackInfo info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
  info.mode = WGPUCallbackMode_AllowSpontaneous;
  info.callback = onTimesMapped;
  info.userdata1 = (void *)(intptr_t)s_timeNow;
  wgpuBufferMapAsync(t->read, WGPUMapMode_Read, 0, (size_t)t->passes * 2 * sizeof(Uint64),
                     info);
  s_timeNow = -1;
}
#endif /* WINBOLO_WEB_GPU_TESTS */

/* ------------------------------------------------------------------ */
/* Stand-ins and depth mirrors                                          */
/* ------------------------------------------------------------------ */

static const char kMirrorWgsl[] =
    "@group(0) @binding(0) var depth : texture_depth_2d;\n"
    "@vertex fn vs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {\n"
    "  let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));\n"
    "  return vec4f(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n"
    "@fragment fn fs(@builtin(position) at : vec4f) -> @location(0) vec4f {\n"
    "  let d = textureLoad(depth, vec2i(at.xy), 0);\n"
    "  return vec4f(d, 0.0, 0.0, 1.0);\n"
    "}\n";

static bool mirrorPipelineMake(SDL_GPUDevice *d) {
  if (d->mirrorPipeline != NULL) return true;
  WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
  e.binding = 0;
  e.visibility = WGPUShaderStage_Fragment;
  e.texture.sampleType = WGPUTextureSampleType_Depth;
  e.texture.viewDimension = WGPUTextureViewDimension_2D;
  WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  ld.entryCount = 1;
  ld.entries = &e;
  d->mirrorLayout = wgpuDeviceCreateBindGroupLayout(d->device, &ld);
  WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pld.bindGroupLayoutCount = 1;
  pld.bindGroupLayouts = &d->mirrorLayout;
  WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(d->device, &pld);
  WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
  wgsl.code = sv(kMirrorWgsl);
  WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  md.nextInChain = &wgsl.chain;
  WGPUShaderModule module = wgpuDeviceCreateShaderModule(d->device, &md);
  WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
  target.format = WGPUTextureFormat_R32Float;
  WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
  fragment.module = module;
  fragment.entryPoint = sv("fs");
  fragment.targetCount = 1;
  fragment.targets = &target;
  WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  pd.label = sv("depth mirror");
  pd.layout = layout;
  pd.vertex.module = module;
  pd.vertex.entryPoint = sv("vs");
  pd.fragment = &fragment;
  d->mirrorPipeline = wgpuDeviceCreateRenderPipeline(d->device, &pd);
  wgpuShaderModuleRelease(module);
  wgpuPipelineLayoutRelease(layout);
  return d->mirrorPipeline != NULL;
}

/* Makes the float copy of a depth texture, with nothing in it yet. */
static bool mirrorMake(SDL_GPUDevice *d, SDL_GPUTexture *t) {
  if (!mirrorPipelineMake(d)) return false;
  if (t->mirror == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = t->info.width;
    info.height = t->info.height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    t->mirror = SDL_CreateGPUTexture(d, &info);
    if (t->mirror == NULL) return false;
#if defined(WINBOLO_WEB_GPU_TESTS)
    if (s_timing) timeKeepMirror((int)info.width, (int)info.height);
#endif
    WGPUTextureViewDescriptor vd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    vd.dimension = WGPUTextureViewDimension_2D;
    vd.mipLevelCount = 1;
    vd.arrayLayerCount = 1;
    vd.aspect = WGPUTextureAspect_DepthOnly;
    WGPUTextureView view = wgpuTextureCreateView(t->texture, &vd);
    WGPUBindGroupEntry ge = WGPU_BIND_GROUP_ENTRY_INIT;
    ge.binding = 0;
    ge.textureView = view;
    WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    gd.layout = d->mirrorLayout;
    gd.entryCount = 1;
    gd.entries = &ge;
    t->mirrorGroup = wgpuDeviceCreateBindGroup(d->device, &gd);
    wgpuTextureViewRelease(view);
  }
  return t->mirror != NULL && t->mirrorGroup != NULL;
}

/* Records the copy of a depth texture's first level into its float copy. */
static void mirrorDraw(SDL_GPUDevice *d, SDL_GPUTexture *t, WGPUCommandEncoder encoder) {
  WGPURenderPassColorAttachment colour = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  colour.view = targetView(t->mirror, 0, 0);
  colour.loadOp = WGPULoadOp_Clear;
  colour.storeOp = WGPUStoreOp_Store;
  WGPURenderPassDescriptor pd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  pd.colorAttachmentCount = 1;
  pd.colorAttachments = &colour;
#if defined(WINBOLO_WEB_GPU_TESTS)
  WGPUPassTimestampWrites times;
  char kind[TIME_KIND];
  SDL_snprintf(kind, sizeof kind, "mirror %ux%u", (unsigned)t->info.width,
               (unsigned)t->info.height);
  pd.timestampWrites = timeWrites(d, kind, &times);
#endif
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &pd);
  wgpuRenderPassEncoderSetPipeline(pass, d->mirrorPipeline);
  wgpuRenderPassEncoderSetBindGroup(pass, 0, t->mirrorGroup, 0, NULL);
  wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
}

/* Brings the float copy of a depth texture's first level up to date, in
   the command buffer after the pass that drew into it. */
static void mirrorRefresh(SDL_GPUCommandBuffer *c, SDL_GPUTexture *t) {
  SDL_GPUDevice *d = c->device;
  if (!mirrorMake(d, t)) return;
  mirrorDraw(d, t, encoderOf(c));
  c->encoderUsed = true;
}

/* After a pass that drew into a depth texture no shader has read yet: the
   work recorded so far is cut off here, and at submit the float copy is
   brought up to date in this place if by then a shader has read the
   texture as a float texture (OP_MIRROR in commandBufferRun). A texture
   that is only ever read as a depth texture never has a copy made. */
static void mirrorLater(SDL_GPUCommandBuffer *c, SDL_GPUTexture *t) {
  encoderCut(c);
  Op *op = opAdd(c);
  if (op == NULL) {
    c->failed = true;
    return;
  }
  op->kind = OP_MIRROR;
  op->mirrorOf = t;
}

/* Makes the float copy of a depth texture if it has none, and fills it at
   once from what the GPU's work submitted so far has left in it. Called
   when a shader is to read the texture as a float texture for the first
   time, and at submit in the place of a pass that drew into it before any
   shader had read it (mirrorLater): so a command buffer recorded at the
   same time (a shadow pass recorded beside the picture that reads it) and
   submitted first brings the copy up to date where its pass ended, and the
   reading draw sees what that pass drew, as it would read the depth
   texture itself. */
static bool mirrorStart(SDL_GPUDevice *d, SDL_GPUTexture *t) {
  if (!mirrorMake(d, t)) return false;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(d->device, NULL);
  mirrorDraw(d, t, enc);
  WGPUCommandBuffer cmds = wgpuCommandEncoderFinish(enc, NULL);
  wgpuCommandEncoderRelease(enc);
  wgpuQueueSubmit(d->queue, 1, &cmds);
  wgpuCommandBufferRelease(cmds);
  return true;
}

static SDL_GPUTexture *standinColour(SDL_GPUDevice *d) {
  if (d->standinColour == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = info.height = 1;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    d->standinColour = SDL_CreateGPUTexture(d, &info);
    if (d->standinColour != NULL) {
      static const Uint8 white[4] = {255, 255, 255, 255};
      WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
      dst.texture = d->standinColour->texture;
      WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
      layout.bytesPerRow = 4;
      layout.rowsPerImage = 1;
      WGPUExtent3D size = {1, 1, 1};
      wgpuQueueWriteTexture(d->queue, &dst, white, 4, &layout, &size);
    }
  }
  return d->standinColour;
}

static SDL_GPUTexture *standinDepth(SDL_GPUDevice *d) {
  if (d->standinDepth == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.width = info.height = 1;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    d->standinDepth = SDL_CreateGPUTexture(d, &info);
    if (d->standinDepth != NULL) {
      /* Cleared to 1.0, the far plane: nothing in the way. */
      WGPURenderPassDepthStencilAttachment ds = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
      ds.view = targetView(d->standinDepth, 0, 0);
      ds.depthLoadOp = WGPULoadOp_Clear;
      ds.depthStoreOp = WGPUStoreOp_Store;
      ds.depthClearValue = 1.0f;
      WGPURenderPassDescriptor pd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
      pd.depthStencilAttachment = &ds;
      WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(d->device, NULL);
      WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &pd);
      wgpuRenderPassEncoderEnd(pass);
      wgpuRenderPassEncoderRelease(pass);
      WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, NULL);
      wgpuQueueSubmit(d->queue, 1, &cb);
      wgpuCommandBufferRelease(cb);
      wgpuCommandEncoderRelease(enc);
    }
  }
  return d->standinDepth;
}

static SDL_GPUSampler *standinSampler(SDL_GPUDevice *d) {
  if (d->standinSampler == NULL) {
    SDL_GPUSamplerCreateInfo info;
    SDL_zero(info);
    d->standinSampler = SDL_CreateGPUSampler(d, &info);
  }
  return d->standinSampler;
}

static void sayOnce(const char *what) {
  static const char *said[8];
  for (int i = 0; i < 8; i++) {
    if (said[i] == what) return;
    if (said[i] == NULL) {
      said[i] = what;
      SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "sdl_gpu_web: %s", what);
      return;
    }
  }
}

/* The texture to bind for a slot declared as decl, and the key the bind
   group cache knows that choice by. */
static WGPUTextureView slotView(SDL_GPUDevice *d, const SlotDecl *decl, SDL_GPUTexture *t,
                                Uint64 *key) {
  if (t == NULL) {
    sayOnce("a texture slot the shader reads has nothing bound; a stand-in is used");
    t = decl->kind == SLOT_DEPTH ? standinDepth(d) : standinColour(d);
    if (t == NULL) return NULL;
  }
  FormatInfo fi = formatInfo(t->info.format);
  if (t->depth) {
    if (decl->kind == SLOT_FLOAT) {
      /* A filterable float texture cannot be a depth texture in WebGPU:
         its float copy, kept up to date after each pass that draws it. */
      t->mirrorWanted = true;
      t->everBound = true;
      if (t->mirror == NULL) {
        sayOnce("a depth texture is read where the shader declares a float texture; "
                "it is read through a float copy, made after each pass that draws it");
        if (!mirrorStart(d, t)) {
          /* No copy can be made: this draw reads the plain white stand-in. */
          t = standinColour(d);
          if (t == NULL) return NULL;
        } else {
          t = t->mirror;
        }
      } else {
        t = t->mirror;
      }
    } else if (decl->kind == SLOT_UNFILTERABLE || decl->kind == SLOT_DEPTH) {
      t->everBound = true;
    }
  } else if (decl->kind == SLOT_DEPTH) {
    sayOnce("a colour texture is bound where the shader declares a depth texture; "
            "a 1x1 depth texture holding 1.0 is read in its place");
    t = standinDepth(d);
    if (t == NULL) return NULL;
  } else if (fi.integer && (decl->kind == SLOT_FLOAT || decl->kind == SLOT_UNFILTERABLE)) {
    sayOnce("an integer texture is bound where the shader declares a float texture");
    t = standinColour(d);
    if (t == NULL) return NULL;
  }
  *key = (t->serial << 2) | 0u;
  return sampleView(t, (WGPUTextureViewDimension)decl->dimension);
}

static Uint32 hashKeys(WGPUBindGroupLayout layout, const Uint64 *keys, Uint32 n) {
  Uint64 h = 1469598103934665603ull ^ (Uint64)(uintptr_t)layout;
  for (Uint32 i = 0; i < n; i++) {
    h ^= keys[i];
    h *= 1099511628211ull;
  }
  return (Uint32)(h ^ (h >> 32));
}

/* Binds the stage's textures and samplers as the pipeline declares them. */
static bool texturesBind(SDL_GPUCommandBuffer *c, int stage) {
  SDL_GPUDevice *d = c->device;
  SDL_GPUGraphicsPipeline *p = c->pipeline;
  StageBinds *sb = &c->binds[stage];
  WGPUBindGroupLayout layout = p->layout[stage];
  int group = stage == 0 ? 0 : 2;
  if (layout == d->emptyLayout) {
    wgpuRenderPassEncoderSetBindGroup(c->pass, (uint32_t)group, d->emptyGroup, 0, NULL);
    sb->current = d->emptyGroup;
    sb->dirty = false;
    return true;
  }
  WGPUBindGroupEntry entries[2 * WEBSDL_SLOTS];
  Uint64 keys[2 * WEBSDL_SLOTS];
  Uint32 n = 0;
  for (int i = 0; i < WEBSDL_SLOTS; i++) {
    const SlotDecl *decl = &p->slots[stage][i];
    if (decl->kind == SLOT_UNUSED) continue;
    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = (uint32_t)(2 * i);
    e.textureView = slotView(d, decl, sb->textures[i], &keys[n]);
    if (e.textureView == NULL) return SDL_SetError("No texture to bind");
    entries[n++] = e;
    if (decl->sampler) {
      SDL_GPUSampler *s = sb->samplers[i] ? sb->samplers[i] : standinSampler(d);
      if (s != NULL && decl->kind == SLOT_DEPTH && !decl->comparison && s->filtering) {
        sayOnce("a filtering sampler is bound for a depth texture; a nearest-pixel "
                "sampler is used in its place");
        s = standinSampler(d);
      }
      if (s == NULL) return SDL_SetError("No sampler to bind");
      WGPUBindGroupEntry se = WGPU_BIND_GROUP_ENTRY_INIT;
      se.binding = (uint32_t)(2 * i + 1);
      se.sampler = s->sampler;
      keys[n] = (s->serial << 2) | 1u;
      entries[n++] = se;
    }
  }
  Uint32 h = hashKeys(layout, keys, n);
  CachedGroup *g = &d->groups[h & (WEBSDL_GROUP_CACHE - 1)];
  if (!(g->group != NULL && g->layout == layout && g->hash == h && g->count == n &&
        SDL_memcmp(g->keys, keys, n * sizeof keys[0]) == 0)) {
    groupDrop(g);
    WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    gd.layout = layout;
    gd.entryCount = n;
    gd.entries = entries;
    g->group = wgpuDeviceCreateBindGroup(d->device, &gd);
    if (g->group == NULL) {
      SDL_zerop(g);
      return SDL_SetError("WebGPU could not make a bind group");
    }
    /* The cache compares layouts by address, so it holds a reference on
       the layout: an address in use here is never reused for another. */
    wgpuBindGroupLayoutAddRef(layout);
    g->layout = layout;
    g->hash = h;
    g->count = n;
    SDL_memcpy(g->keys, keys, n * sizeof keys[0]);
  }
  wgpuRenderPassEncoderSetBindGroup(c->pass, (uint32_t)group, g->group, 0, NULL);
  sb->current = g->group;
  sb->dirty = false;
  return true;
}

/* ------------------------------------------------------------------ */
/* Render passes                                                        */
/* ------------------------------------------------------------------ */

static WGPULoadOp loadOf(SDL_GPULoadOp op) {
  /* WebGPU has no "don't care" load: a clear costs no more. */
  return op == SDL_GPU_LOADOP_LOAD ? WGPULoadOp_Load : WGPULoadOp_Clear;
}

static WGPUStoreOp storeOf(SDL_GPUStoreOp op) {
  return (op == SDL_GPU_STOREOP_STORE || op == SDL_GPU_STOREOP_RESOLVE_AND_STORE)
             ? WGPUStoreOp_Store
             : WGPUStoreOp_Discard;
}

SDL_GPURenderPass *SDL_BeginGPURenderPass(
    SDL_GPUCommandBuffer *command_buffer, const SDL_GPUColorTargetInfo *color_target_infos,
    Uint32 num_color_targets, const SDL_GPUDepthStencilTargetInfo *depth_stencil_target_info) {
  SDL_GPUCommandBuffer *c = command_buffer;
  if (c == NULL) {
    SDL_InvalidParamError("command_buffer");
    return NULL;
  }
  if (c->pass != NULL || c->inCopyPass) {
    SDL_SetError("A pass is already open on this command buffer");
    return NULL;
  }
  if (num_color_targets > WEBSDL_MAX_TARGETS) {
    SDL_SetError("Too many colour targets");
    return NULL;
  }
  if (num_color_targets == 0 && depth_stencil_target_info == NULL) {
    SDL_SetError("A render pass needs a colour or a depth target");
    return NULL;
  }
  if (deviceLost(c->device)) {
    failLost();
    return NULL;
  }
  WGPURenderPassColorAttachment colour[WEBSDL_MAX_TARGETS];
  for (Uint32 i = 0; i < num_color_targets; i++) {
    const SDL_GPUColorTargetInfo *ti = &color_target_infos[i];
    WGPURenderPassColorAttachment a = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    if (ti->texture == NULL) {
      SDL_SetError("Colour target %u has no texture", (unsigned)i);
      return NULL;
    }
    if (cellFailed(ti->texture->error)) {
      SDL_SetError("Colour target %u could not be made: %s", (unsigned)i,
                   ti->texture->error->message);
      return NULL;
    }
    a.view = targetView(ti->texture, ti->mip_level,
                        ti->texture->info.type == SDL_GPU_TEXTURETYPE_3D ? 0
                                                                         : ti->layer_or_depth_plane);
    if (ti->texture->info.type == SDL_GPU_TEXTURETYPE_3D) a.depthSlice = ti->layer_or_depth_plane;
    a.loadOp = loadOf(ti->load_op);
    a.storeOp = storeOf(ti->store_op);
    a.clearValue.r = ti->clear_color.r;
    a.clearValue.g = ti->clear_color.g;
    a.clearValue.b = ti->clear_color.b;
    a.clearValue.a = ti->clear_color.a;
    if (ti->store_op == SDL_GPU_STOREOP_RESOLVE ||
        ti->store_op == SDL_GPU_STOREOP_RESOLVE_AND_STORE) {
      if (ti->resolve_texture == NULL) {
        SDL_SetError("A resolve needs a resolve texture");
        return NULL;
      }
      a.resolveTarget = targetView(ti->resolve_texture, ti->resolve_mip_level,
                                   ti->resolve_layer);
      /* The texture keeps its views (targetView), so nothing is let go of
         here; a level or layer it does not have fails the pass. */
      if (a.resolveTarget == NULL) {
        SDL_SetError("Colour target %u: the resolve texture has no such level or layer",
                     (unsigned)i);
        return NULL;
      }
    }
    if (a.view == NULL) {
      SDL_SetError("Colour target %u: no such level or layer", (unsigned)i);
      return NULL;
    }
    colour[i] = a;
  }
  WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
  WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  desc.colorAttachmentCount = num_color_targets;
  desc.colorAttachments = num_color_targets > 0 ? colour : NULL;
  c->passDepth = NULL;
  if (depth_stencil_target_info != NULL) {
    const SDL_GPUDepthStencilTargetInfo *di = depth_stencil_target_info;
    if (di->texture == NULL) {
      SDL_SetError("The depth target has no texture");
      return NULL;
    }
    if (cellFailed(di->texture->error)) {
      SDL_SetError("The depth target could not be made: %s", di->texture->error->message);
      return NULL;
    }
    depth.view = targetView(di->texture, di->mip_level, di->layer);
    if (depth.view == NULL) {
      SDL_SetError("The depth target has no such level or layer");
      return NULL;
    }
    depth.depthLoadOp = loadOf(di->load_op);
    depth.depthStoreOp = storeOf(di->store_op);
    depth.depthClearValue = di->clear_depth;
    if (di->texture->stencil) {
      depth.stencilLoadOp = loadOf(di->stencil_load_op);
      depth.stencilStoreOp = storeOf(di->stencil_store_op);
      depth.stencilClearValue = di->clear_stencil;
    }
    desc.depthStencilAttachment = &depth;
    if ((di->texture->info.usage & SDL_GPU_TEXTUREUSAGE_SAMPLER) &&
        depth.depthStoreOp == WGPUStoreOp_Store) {
      c->passDepth = di->texture;
    }
  }
#if defined(WINBOLO_WEB_GPU_TESTS)
  /* The pass's kind for its time: its targets' sizes, formats and samples. */
  WGPUPassTimestampWrites times;
  char kind[TIME_KIND];
  kind[0] = '\0';
  if (s_timing) {
    if (num_color_targets > 0) {
      const SDL_GPUTexture *ct = color_target_infos[0].texture;
      SDL_snprintf(kind, sizeof kind, "colour%u %ux%u f%d s%u", (unsigned)num_color_targets,
                   (unsigned)(ct->info.width >> color_target_infos[0].mip_level),
                   (unsigned)(ct->info.height >> color_target_infos[0].mip_level),
                   (int)ct->info.format, (unsigned)ct->samples);
    } else {
      SDL_strlcpy(kind, "depth only", sizeof kind);
    }
    if (depth_stencil_target_info != NULL) {
      char more[32];
      SDL_snprintf(more, sizeof more, " +depth %ux%u s%u",
                   (unsigned)depth_stencil_target_info->texture->info.width,
                   (unsigned)depth_stencil_target_info->texture->info.height,
                   (unsigned)depth_stencil_target_info->texture->samples);
      SDL_strlcat(kind, more, sizeof kind);
    }
    desc.timestampWrites = timeWrites(c->device, kind, &times);
  }
#endif
  c->pass = wgpuCommandEncoderBeginRenderPass(encoderOf(c), &desc);
  c->encoderUsed = true;
  c->pipeline = NULL;
  c->binds[0].current = NULL;
  c->binds[1].current = NULL;
  c->binds[0].dirty = c->binds[1].dirty = true;
  return &c->renderPassHandle;
}

void SDL_BindGPUGraphicsPipeline(SDL_GPURenderPass *render_pass,
                                 SDL_GPUGraphicsPipeline *graphics_pipeline) {
  if (render_pass == NULL || graphics_pipeline == NULL) return;
  SDL_GPUCommandBuffer *c = render_pass->cmd;
  if (c->pass == NULL) return;
  if (c->pipeline == graphics_pipeline) return;
  /* One still being made in the background is bound once it has come;
     until then the draws with it are left out (drawReady). */
  if (graphics_pipeline->pipeline != NULL) {
    wgpuRenderPassEncoderSetPipeline(c->pass, graphics_pipeline->pipeline);
  }
  if (c->pipeline == NULL ||
      c->pipeline->layout[0] != graphics_pipeline->layout[0] ||
      SDL_memcmp(c->pipeline->slots[0], graphics_pipeline->slots[0], sizeof c->pipeline->slots[0]) != 0) {
    c->binds[0].dirty = true;
    c->binds[0].current = NULL;
  }
  if (c->pipeline == NULL ||
      c->pipeline->layout[1] != graphics_pipeline->layout[1] ||
      SDL_memcmp(c->pipeline->slots[1], graphics_pipeline->slots[1], sizeof c->pipeline->slots[1]) != 0) {
    c->binds[1].dirty = true;
    c->binds[1].current = NULL;
  }
  bool first = c->pipeline == NULL;
  c->pipeline = graphics_pipeline;
  if (first) {
    /* The uniform groups are set again in a new pass. */
    c->uniformsDirty[0] = c->uniformsDirty[1] = true;
    c->binds[0].current = c->binds[1].current = NULL;
  }
}

void SDL_SetGPUViewport(SDL_GPURenderPass *render_pass, const SDL_GPUViewport *viewport) {
  if (render_pass == NULL || viewport == NULL || render_pass->cmd->pass == NULL) return;
  wgpuRenderPassEncoderSetViewport(render_pass->cmd->pass, viewport->x, viewport->y,
                                   viewport->w, viewport->h, viewport->min_depth,
                                   viewport->max_depth);
}

void SDL_SetGPUScissor(SDL_GPURenderPass *render_pass, const SDL_Rect *scissor) {
  if (render_pass == NULL || scissor == NULL || render_pass->cmd->pass == NULL) return;
  wgpuRenderPassEncoderSetScissorRect(render_pass->cmd->pass, (uint32_t)SDL_max(scissor->x, 0),
                                      (uint32_t)SDL_max(scissor->y, 0),
                                      (uint32_t)SDL_max(scissor->w, 0),
                                      (uint32_t)SDL_max(scissor->h, 0));
}

void SDL_SetGPUBlendConstants(SDL_GPURenderPass *render_pass, SDL_FColor blend_constants) {
  if (render_pass == NULL || render_pass->cmd->pass == NULL) return;
  WGPUColor colour = {blend_constants.r, blend_constants.g, blend_constants.b,
                      blend_constants.a};
  wgpuRenderPassEncoderSetBlendConstant(render_pass->cmd->pass, &colour);
}

void SDL_SetGPUStencilReference(SDL_GPURenderPass *render_pass, Uint8 reference) {
  if (render_pass == NULL || render_pass->cmd->pass == NULL) return;
  wgpuRenderPassEncoderSetStencilReference(render_pass->cmd->pass, reference);
}

void SDL_BindGPUVertexBuffers(SDL_GPURenderPass *render_pass, Uint32 first_slot,
                              const SDL_GPUBufferBinding *bindings, Uint32 num_bindings) {
  if (render_pass == NULL || bindings == NULL || render_pass->cmd->pass == NULL) return;
  /* SDL's own front end takes no binding past its sixteenth vertex buffer. */
  if ((Uint64)first_slot + num_bindings > WEBSDL_VERTEX_BUFFERS) {
    SDL_SetError("first_binding + num_bindings exceeds MAX_VERTEX_BUFFERS");
    return;
  }
  for (Uint32 i = 0; i < num_bindings; i++) {
    SDL_GPUBuffer *b = bindings[i].buffer;
    if (b == NULL) continue;
    wgpuRenderPassEncoderSetVertexBuffer(render_pass->cmd->pass, first_slot + i, b->buffer,
                                         bindings[i].offset, WGPU_WHOLE_SIZE);
  }
}

void SDL_BindGPUIndexBuffer(SDL_GPURenderPass *render_pass, const SDL_GPUBufferBinding *binding,
                            SDL_GPUIndexElementSize index_element_size) {
  if (render_pass == NULL || binding == NULL || binding->buffer == NULL ||
      render_pass->cmd->pass == NULL) {
    return;
  }
  wgpuRenderPassEncoderSetIndexBuffer(render_pass->cmd->pass, binding->buffer->buffer,
                                      index_element_size == SDL_GPU_INDEXELEMENTSIZE_32BIT
                                          ? WGPUIndexFormat_Uint32
                                          : WGPUIndexFormat_Uint16,
                                      binding->offset, WGPU_WHOLE_SIZE);
}

static void bindSamplers(SDL_GPURenderPass *render_pass, int stage, Uint32 first_slot,
                         const SDL_GPUTextureSamplerBinding *bindings, Uint32 n) {
  if (render_pass == NULL || bindings == NULL) return;
  SDL_GPUCommandBuffer *c = render_pass->cmd;
  StageBinds *sb = &c->binds[stage];
  for (Uint32 i = 0; i < n && first_slot + i < WEBSDL_SLOTS; i++) {
    if (sb->textures[first_slot + i] != bindings[i].texture ||
        sb->samplers[first_slot + i] != bindings[i].sampler) {
      sb->textures[first_slot + i] = bindings[i].texture;
      sb->samplers[first_slot + i] = bindings[i].sampler;
      sb->dirty = true;
    }
  }
}

void SDL_BindGPUVertexSamplers(SDL_GPURenderPass *render_pass, Uint32 first_slot,
                               const SDL_GPUTextureSamplerBinding *texture_sampler_bindings,
                               Uint32 num_bindings) {
  bindSamplers(render_pass, 0, first_slot, texture_sampler_bindings, num_bindings);
}

void SDL_BindGPUFragmentSamplers(SDL_GPURenderPass *render_pass, Uint32 first_slot,
                                 const SDL_GPUTextureSamplerBinding *texture_sampler_bindings,
                                 Uint32 num_bindings) {
  bindSamplers(render_pass, 1, first_slot, texture_sampler_bindings, num_bindings);
}

void SDL_BindGPUVertexStorageTextures(SDL_GPURenderPass *render_pass, Uint32 first_slot,
                                      SDL_GPUTexture *const *storage_textures,
                                      Uint32 num_bindings) {
  (void)render_pass;
  (void)first_slot;
  (void)storage_textures;
  (void)num_bindings;
  SDL_SetError("Storage textures are not available in the web GPU layer");
}

void SDL_BindGPUVertexStorageBuffers(SDL_GPURenderPass *render_pass, Uint32 first_slot,
                                     SDL_GPUBuffer *const *storage_buffers,
                                     Uint32 num_bindings) {
  (void)render_pass;
  (void)first_slot;
  (void)storage_buffers;
  (void)num_bindings;
  SDL_SetError("Storage buffers are not available in the web GPU layer");
}

void SDL_BindGPUFragmentStorageTextures(SDL_GPURenderPass *render_pass, Uint32 first_slot,
                                        SDL_GPUTexture *const *storage_textures,
                                        Uint32 num_bindings) {
  SDL_BindGPUVertexStorageTextures(render_pass, first_slot, storage_textures, num_bindings);
}

void SDL_BindGPUFragmentStorageBuffers(SDL_GPURenderPass *render_pass, Uint32 first_slot,
                                       SDL_GPUBuffer *const *storage_buffers,
                                       Uint32 num_bindings) {
  SDL_BindGPUVertexStorageBuffers(render_pass, first_slot, storage_buffers, num_bindings);
}

/* Everything a draw needs bound. False if it cannot be drawn. */
static bool drawReady(SDL_GPURenderPass *render_pass) {
  if (render_pass == NULL) return false;
  SDL_GPUCommandBuffer *c = render_pass->cmd;
  if (c->pass == NULL || c->pipeline == NULL || c->failed) return false;
  if (cellFailed(c->pipeline->error)) {
    sayOnce("a draw with a pipeline WebGPU refused is left out");
    return false;
  }
  if (c->pipeline->pipeline == NULL) {
    sayOnce("a draw with a pipeline still being made in the background is left out");
    return false;
  }
  bool newPass = c->binds[0].current == NULL && c->binds[1].current == NULL;
  for (int s = 0; s < 2; s++) {
    if (c->binds[s].dirty || c->binds[s].current == NULL) {
      if (!texturesBind(c, s)) return false;
    }
  }
  for (int s = 0; s < 2; s++) {
    if (!uniformsBind(c, s, newPass)) return false;
  }
  return true;
}

void SDL_DrawGPUPrimitives(SDL_GPURenderPass *render_pass, Uint32 num_vertices,
                           Uint32 num_instances, Uint32 first_vertex, Uint32 first_instance) {
  if (!drawReady(render_pass)) return;
  wgpuRenderPassEncoderDraw(render_pass->cmd->pass, num_vertices, num_instances, first_vertex,
                            first_instance);
}

void SDL_DrawGPUIndexedPrimitives(SDL_GPURenderPass *render_pass, Uint32 num_indices,
                                  Uint32 num_instances, Uint32 first_index,
                                  Sint32 vertex_offset, Uint32 first_instance) {
  if (!drawReady(render_pass)) return;
  wgpuRenderPassEncoderDrawIndexed(render_pass->cmd->pass, num_indices, num_instances,
                                   first_index, vertex_offset, first_instance);
}

void SDL_DrawGPUPrimitivesIndirect(SDL_GPURenderPass *render_pass, SDL_GPUBuffer *buffer,
                                   Uint32 offset, Uint32 draw_count) {
  if (buffer == NULL || !drawReady(render_pass)) return;
  for (Uint32 i = 0; i < draw_count; i++) {
    wgpuRenderPassEncoderDrawIndirect(render_pass->cmd->pass, buffer->buffer,
                                      offset + i * sizeof(SDL_GPUIndirectDrawCommand));
  }
}

void SDL_DrawGPUIndexedPrimitivesIndirect(SDL_GPURenderPass *render_pass,
                                          SDL_GPUBuffer *buffer, Uint32 offset,
                                          Uint32 draw_count) {
  if (buffer == NULL || !drawReady(render_pass)) return;
  for (Uint32 i = 0; i < draw_count; i++) {
    wgpuRenderPassEncoderDrawIndexedIndirect(
        render_pass->cmd->pass, buffer->buffer,
        offset + i * sizeof(SDL_GPUIndexedIndirectDrawCommand));
  }
}

void SDL_EndGPURenderPass(SDL_GPURenderPass *render_pass) {
  if (render_pass == NULL) return;
  SDL_GPUCommandBuffer *c = render_pass->cmd;
  if (c->pass == NULL) return;
  wgpuRenderPassEncoderEnd(c->pass);
  wgpuRenderPassEncoderRelease(c->pass);
  c->pass = NULL;
  c->pipeline = NULL;
  SDL_GPUTexture *t = c->passDepth;
  c->passDepth = NULL;
#if defined(WINBOLO_WEB_GPU_TESTS)
  /* The page asked for the float copies to be left as they are, to time
     the frame without them (the picture is then wrong). */
  if (s_skipMirrors) t = NULL;
#endif
  /* A depth texture drawn here that a shader reads as a float texture
     gets its float copy redone; one that no shader has read yet, at submit
     if a shader has read it as a float texture by then. */
  if (t != NULL && t->info.type == SDL_GPU_TEXTURETYPE_2D && t->samples == 1) {
    if (t->mirrorWanted) {
      mirrorRefresh(c, t);
    } else if (!t->everBound) {
      mirrorLater(c, t);
    }
  }
}

/* ------------------------------------------------------------------ */
/* Copy passes                                                          */
/* ------------------------------------------------------------------ */

SDL_GPUCopyPass *SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer *command_buffer) {
  if (command_buffer == NULL) {
    SDL_InvalidParamError("command_buffer");
    return NULL;
  }
  if (command_buffer->pass != NULL || command_buffer->inCopyPass) {
    SDL_SetError("A pass is already open on this command buffer");
    return NULL;
  }
  command_buffer->inCopyPass = true;
  return &command_buffer->copyPassHandle;
}

void SDL_EndGPUCopyPass(SDL_GPUCopyPass *copy_pass) {
  if (copy_pass == NULL) return;
  copy_pass->cmd->inCopyPass = false;
}

void SDL_UploadToGPUBuffer(SDL_GPUCopyPass *copy_pass,
                           const SDL_GPUTransferBufferLocation *source,
                           const SDL_GPUBufferRegion *destination, bool cycle) {
  (void)cycle; /* queue order keeps earlier work's view of the buffer */
  if (copy_pass == NULL || source == NULL || destination == NULL ||
      source->transfer_buffer == NULL || destination->buffer == NULL) {
    return;
  }
  SDL_GPUCommandBuffer *c = copy_pass->cmd;
  SDL_GPUTransferBuffer *t = source->transfer_buffer;
  if (destination->offset % 4 != 0) {
    SDL_SetError("WebGPU writes buffers at 4-byte offsets");
    c->failed = true;
    return;
  }
  if ((Uint64)source->offset + destination->size > t->size ||
      (Uint64)destination->offset + destination->size > destination->buffer->size) {
    SDL_SetError("Upload out of range");
    c->failed = true;
    return;
  }
  encoderCut(c);
  Op *op = opAdd(c);
  if (op == NULL) {
    c->failed = true;
    return;
  }
  op->kind = OP_WRITE_BUFFER;
  op->buffer = destination->buffer->buffer;
  wgpuBufferAddRef(op->buffer);
  op->offset = destination->offset;
  op->block = t->current;
  op->block->pending++;
  op->srcOffset = source->offset;
  /* Whole words, as SDL's WebGPU driver writes them. */
  op->size = alignUp(destination->size, 4u);
}

void SDL_UploadToGPUTexture(SDL_GPUCopyPass *copy_pass,
                            const SDL_GPUTextureTransferInfo *source,
                            const SDL_GPUTextureRegion *destination, bool cycle) {
  (void)cycle;
  if (copy_pass == NULL || source == NULL || destination == NULL ||
      source->transfer_buffer == NULL || destination->texture == NULL) {
    return;
  }
  SDL_GPUCommandBuffer *c = copy_pass->cmd;
  SDL_GPUTexture *tex = destination->texture;
  SDL_GPUTransferBuffer *t = source->transfer_buffer;
  FormatInfo fi = formatInfo(tex->info.format);
  Uint32 rowPixels = source->pixels_per_row ? source->pixels_per_row : destination->w;
  Uint32 layerRows = source->rows_per_layer ? source->rows_per_layer : destination->h;
  Uint32 blocksAcross = (rowPixels + fi.block - 1) / fi.block;
  Uint32 blocksDown = (layerRows + fi.block - 1) / fi.block;
  Uint32 bytesPerRow = blocksAcross * fi.bytes;
  Uint32 lastRows = (destination->h + fi.block - 1) / fi.block;
  Uint32 lastRowBytes = ((destination->w + fi.block - 1) / fi.block) * fi.bytes;
  Uint64 size = (Uint64)bytesPerRow * blocksDown * (destination->d - 1) +
                (Uint64)bytesPerRow * (lastRows - 1) + lastRowBytes;
  if (destination->d == 0 || destination->h == 0 || destination->w == 0) return;
  if (source->offset + size > t->size) {
    SDL_SetError("Texture upload out of range of the transfer buffer");
    c->failed = true;
    return;
  }
  encoderCut(c);
  Op *op = opAdd(c);
  if (op == NULL) {
    c->failed = true;
    return;
  }
  op->kind = OP_WRITE_TEXTURE;
  op->dst.texture = tex->texture;
  wgpuTextureAddRef(op->dst.texture);
  op->dst.mipLevel = destination->mip_level;
  op->dst.origin.x = destination->x;
  op->dst.origin.y = destination->y;
  op->dst.origin.z = tex->info.type == SDL_GPU_TEXTURETYPE_3D ? destination->z
                                                                : destination->layer;
  op->dst.aspect = WGPUTextureAspect_All;
  op->layout.offset = 0;
  op->layout.bytesPerRow = bytesPerRow;
  op->layout.rowsPerImage = blocksDown;
  op->extent.width = destination->w;
  op->extent.height = destination->h;
  op->extent.depthOrArrayLayers = destination->d;
  op->block = t->current;
  op->block->pending++;
  op->srcOffset = source->offset;
  op->size = (Uint32)size;
}

void SDL_CopyGPUTextureToTexture(SDL_GPUCopyPass *copy_pass,
                                 const SDL_GPUTextureLocation *source,
                                 const SDL_GPUTextureLocation *destination, Uint32 w, Uint32 h,
                                 Uint32 d, bool cycle) {
  (void)cycle;
  if (copy_pass == NULL || source == NULL || destination == NULL || source->texture == NULL ||
      destination->texture == NULL) {
    return;
  }
  SDL_GPUCommandBuffer *c = copy_pass->cmd;
  WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  from.texture = source->texture->texture;
  from.mipLevel = source->mip_level;
  from.origin.x = source->x;
  from.origin.y = source->y;
  from.origin.z = source->texture->info.type == SDL_GPU_TEXTURETYPE_3D ? source->z
                                                                        : source->layer;
  to.texture = destination->texture->texture;
  to.mipLevel = destination->mip_level;
  to.origin.x = destination->x;
  to.origin.y = destination->y;
  to.origin.z = destination->texture->info.type == SDL_GPU_TEXTURETYPE_3D ? destination->z
                                                                           : destination->layer;
  WGPUExtent3D size = {w, h, d};
  wgpuCommandEncoderCopyTextureToTexture(encoderOf(c), &from, &to, &size);
  c->encoderUsed = true;
}

void SDL_CopyGPUBufferToBuffer(SDL_GPUCopyPass *copy_pass, const SDL_GPUBufferLocation *source,
                               const SDL_GPUBufferLocation *destination, Uint32 size,
                               bool cycle) {
  (void)cycle;
  if (copy_pass == NULL || source == NULL || destination == NULL || source->buffer == NULL ||
      destination->buffer == NULL) {
    return;
  }
  SDL_GPUCommandBuffer *c = copy_pass->cmd;
  wgpuCommandEncoderCopyBufferToBuffer(encoderOf(c), source->buffer->buffer, source->offset,
                                       destination->buffer->buffer, destination->offset,
                                       alignUp(size, 4u));
  c->encoderUsed = true;
}

static Download *downloadAdd(SDL_GPUCommandBuffer *c) {
  if (c->numDownloads == c->capDownloads) {
    int cap = c->capDownloads ? c->capDownloads * 2 : 4;
    Download *grown = SDL_realloc(c->downloads, (size_t)cap * sizeof *grown);
    if (grown == NULL) return NULL;
    c->downloads = grown;
    c->capDownloads = cap;
  }
  Download *dl = &c->downloads[c->numDownloads++];
  SDL_zerop(dl);
  return dl;
}

/* size is a whole number of 4-byte words, checked against the device's
   largest buffer (readbackFits). */
static WGPUBuffer readbackBuffer(SDL_GPUDevice *d, Uint64 size) {
  WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
  desc.label = sv("SDL download");
  desc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
  desc.size = size;
  return wgpuDeviceCreateBuffer(d->device, &desc);
}

/* Whether a download of size bytes fits in one buffer of this device, and
   in the 32-bit sizes the page's memory is addressed with. */
static bool readbackFits(SDL_GPUDevice *d, Uint64 size) {
  return size > 0 && size <= d->limits.maxBufferSize && size <= (Uint64)SDL_MAX_UINT32;
}

/* The bytes a texel of the aspect a download copies: a depth texture's
   depth alone (WebGPU copies one aspect), which for Depth32FloatStencil8 is
   its 4-byte float without the stencil byte. */
static Uint32 copyTexelBytes(const FormatInfo *fi) {
  if (fi->format == WGPUTextureFormat_Depth32FloatStencil8) return 4;
  return fi->bytes;
}

void SDL_DownloadFromGPUTexture(SDL_GPUCopyPass *copy_pass,
                                const SDL_GPUTextureRegion *source,
                                const SDL_GPUTextureTransferInfo *destination) {
  if (copy_pass == NULL || source == NULL || destination == NULL || source->texture == NULL ||
      destination->transfer_buffer == NULL) {
    return;
  }
  SDL_GPUCommandBuffer *c = copy_pass->cmd;
  SDL_GPUTexture *tex = source->texture;
  SDL_GPUTransferBuffer *t = destination->transfer_buffer;
  FormatInfo fi = formatInfo(tex->info.format);
  if (fi.block != 1 || fi.format == WGPUTextureFormat_Depth24Plus ||
      fi.format == WGPUTextureFormat_Depth24PlusStencil8) {
    SDL_SetError("WebGPU cannot copy this texture format out");
    c->failed = true;
    return;
  }
  if (tex->samples > 1) {
    SDL_SetError("A multisampled texture cannot be downloaded");
    c->failed = true;
    return;
  }
  /* The region must lie inside the level it names, as SDL's own drivers
     check: a copy WebGPU refuses would leave the transfer buffer as it
     was. */
  Uint32 layers = source->d ? source->d : 1;
  if (source->mip_level >= tex->info.num_levels) {
    SDL_SetError("Texture download from level %u of a texture with %u",
                 (unsigned)source->mip_level, (unsigned)tex->info.num_levels);
    c->failed = true;
    return;
  }
  {
    Uint32 lw = SDL_max(tex->info.width >> source->mip_level, 1u);
    Uint32 lh = SDL_max(tex->info.height >> source->mip_level, 1u);
    bool is3d = tex->info.type == SDL_GPU_TEXTURETYPE_3D;
    Uint32 ld = is3d ? SDL_max(tex->info.layer_count_or_depth >> source->mip_level, 1u)
                     : tex->layers;
    Uint64 first = is3d ? source->z : source->layer;
    if (source->w == 0 || source->h == 0 || (Uint64)source->x + source->w > lw ||
        (Uint64)source->y + source->h > lh || first + layers > ld) {
      SDL_SetError("Texture download region %u,%u,%u %ux%ux%u is outside level %u "
                   "(%ux%ux%u)",
                   (unsigned)source->x, (unsigned)source->y, (unsigned)first,
                   (unsigned)source->w, (unsigned)source->h, (unsigned)layers,
                   (unsigned)source->mip_level, (unsigned)lw, (unsigned)lh, (unsigned)ld);
      c->failed = true;
      return;
    }
  }
  Uint32 texel = copyTexelBytes(&fi);
  Uint64 rowBytes = (Uint64)source->w * texel;
  Uint64 padded = (rowBytes + 255u) & ~(Uint64)255u;
  Uint32 dstRowPixels = destination->pixels_per_row ? destination->pixels_per_row : source->w;
  Uint32 dstRows = destination->rows_per_layer ? destination->rows_per_layer : source->h;
  Uint64 dstRowPitch = (Uint64)dstRowPixels * texel;
  Uint64 dstLayerPitch = dstRowPitch * dstRows;
  Uint64 need = dstLayerPitch * (layers - 1) + dstRowPitch * (source->h - 1) + rowBytes;
  if (dstRowPixels < source->w || dstRows < source->h ||
      (Uint64)destination->offset + need > t->size || dstLayerPitch > SDL_MAX_UINT32) {
    SDL_SetError("Texture download out of range of the transfer buffer");
    c->failed = true;
    return;
  }
  Uint64 readbackSize = padded * source->h * layers;
  if (!readbackFits(c->device, readbackSize)) {
    SDL_SetError("Texture download of %llu bytes is past this WebGPU device's largest "
                 "buffer (%llu)",
                 (unsigned long long)readbackSize,
                 (unsigned long long)c->device->limits.maxBufferSize);
    c->failed = true;
    return;
  }
  Download *dl = downloadAdd(c);
  if (dl == NULL) {
    c->failed = true;
    return;
  }
  dl->readbackSize = readbackSize;
  dl->readback = readbackBuffer(c->device, dl->readbackSize);
  if (dl->readback == NULL) {
    c->numDownloads--;
    SDL_SetError("WebGPU could not make the download's buffer");
    c->failed = true;
    return;
  }
  dl->block = t->current;
  dl->block->pending++;
  dl->dstOffset = destination->offset;
  dl->rowBytes = (Uint32)rowBytes;
  dl->paddedRow = (Uint32)padded;
  dl->dstRowPitch = (Uint32)dstRowPitch;
  dl->rows = source->h;
  dl->layers = layers;
  dl->dstLayerPitch = (Uint32)dstLayerPitch;
  dl->device = c->device;
  WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  from.texture = tex->texture;
  from.mipLevel = source->mip_level;
  from.origin.x = source->x;
  from.origin.y = source->y;
  from.origin.z = tex->info.type == SDL_GPU_TEXTURETYPE_3D ? source->z : source->layer;
  from.aspect = tex->depth ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
  WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
  to.buffer = dl->readback;
  to.layout.offset = 0;
  to.layout.bytesPerRow = (Uint32)padded;
  to.layout.rowsPerImage = source->h;
  WGPUExtent3D size = {source->w, source->h, layers};
  wgpuCommandEncoderCopyTextureToBuffer(encoderOf(c), &from, &to, &size);
  c->encoderUsed = true;
}

void SDL_DownloadFromGPUBuffer(SDL_GPUCopyPass *copy_pass, const SDL_GPUBufferRegion *source,
                               const SDL_GPUTransferBufferLocation *destination) {
  if (copy_pass == NULL || source == NULL || destination == NULL || source->buffer == NULL ||
      destination->transfer_buffer == NULL) {
    return;
  }
  SDL_GPUCommandBuffer *c = copy_pass->cmd;
  SDL_GPUTransferBuffer *t = destination->transfer_buffer;
  if ((Uint64)destination->offset + source->size > t->size || source->offset % 4 != 0 ||
      source->size == 0 ||
      (Uint64)source->offset + (((Uint64)source->size + 3u) & ~(Uint64)3u) >
          (((Uint64)source->buffer->size + 3u) & ~(Uint64)3u)) {
    SDL_SetError("Buffer download out of range or not at a 4-byte offset");
    c->failed = true;
    return;
  }
  Uint64 size = ((Uint64)source->size + 3u) & ~(Uint64)3u;
  if (!readbackFits(c->device, size)) {
    SDL_SetError("Buffer download past this WebGPU device's largest buffer");
    c->failed = true;
    return;
  }
  Download *dl = downloadAdd(c);
  if (dl == NULL) {
    c->failed = true;
    return;
  }
  dl->readbackSize = size;
  dl->readback = readbackBuffer(c->device, size);
  if (dl->readback == NULL) {
    c->numDownloads--;
    SDL_SetError("WebGPU could not make the download's buffer");
    c->failed = true;
    return;
  }
  dl->block = t->current;
  dl->block->pending++;
  dl->dstOffset = destination->offset;
  dl->rowBytes = source->size;
  dl->paddedRow = (Uint32)size;
  dl->dstRowPitch = source->size;
  dl->rows = 1;
  dl->layers = 1;
  dl->device = c->device;
  wgpuCommandEncoderCopyBufferToBuffer(encoderOf(c), source->buffer->buffer, source->offset,
                                       dl->readback, 0, size);
  c->encoderUsed = true;
}

static void onMapped(WGPUMapAsyncStatus status, WGPUStringView message, void *u1, void *u2) {
  Download *dl = u1;
  (void)message;
  (void)u2;
  if (status == WGPUMapAsyncStatus_Success) {
    const Uint8 *src =
        wgpuBufferGetConstMappedRange(dl->readback, 0, (size_t)dl->readbackSize);
    if (src != NULL) {
      Uint8 *dst = dl->block->data + dl->dstOffset;
      for (Uint32 layer = 0; layer < dl->layers; layer++) {
        for (Uint32 row = 0; row < dl->rows; row++) {
          SDL_memcpy(dst + (size_t)layer * dl->dstLayerPitch + (size_t)row * dl->dstRowPitch,
                     src + ((size_t)layer * dl->rows + row) * dl->paddedRow, dl->rowBytes);
        }
      }
    }
    wgpuBufferUnmap(dl->readback);
  } else if (dl->fence != NULL && !dl->fence->failed) {
    dl->fence->failed = true;
    SDL_snprintf(dl->fence->why, sizeof dl->fence->why, "a download was not mapped (%d)",
                 (int)status);
  }
  wgpuBufferRelease(dl->readback);
  dl->block->pending--;
  blockSettle(dl->block);
  /* The device, unless it has been destroyed meanwhile (which cleared
     dl->device), no longer waits on this one. */
  SDL_GPUDevice *d = dl->device;
  if (d != NULL) {
    if (dl->prevInFlight != NULL) {
      dl->prevInFlight->nextInFlight = dl->nextInFlight;
    } else {
      d->inFlight = dl->nextInFlight;
    }
    if (dl->nextInFlight != NULL) dl->nextInFlight->prevInFlight = dl->prevInFlight;
    if (d->downloadsInFlight > 0) d->downloadsInFlight--;
  }
  if (dl->fence != NULL) {
    dl->fence->outstanding--;
    fenceSettle(dl->fence);
  }
  SDL_free(dl);
}

/* After the submit: asks for each download's buffer, which the browser
   maps once the copy is done. */
static void downloadsStart(SDL_GPUCommandBuffer *c, SDL_GPUFence *fence) {
  for (int i = 0; i < c->numDownloads; i++) {
    Download *dl = SDL_malloc(sizeof *dl);
    if (dl == NULL || fence == NULL) {
      Download *src = &c->downloads[i];
      wgpuBufferRelease(src->readback);
      src->block->pending--;
      blockSettle(src->block);
      SDL_free(dl);
      continue;
    }
    *dl = c->downloads[i];
    dl->fence = fence;
    fence->outstanding++;
    SDL_GPUDevice *d = c->device;
    dl->device = d;
    dl->prevInFlight = NULL;
    dl->nextInFlight = d->inFlight;
    if (d->inFlight != NULL) d->inFlight->prevInFlight = dl;
    d->inFlight = dl;
    d->downloadsInFlight++;
    WGPUBufferMapCallbackInfo info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    info.mode = WGPUCallbackMode_AllowSpontaneous;
    info.callback = onMapped;
    info.userdata1 = dl;
    wgpuBufferMapAsync(dl->readback, WGPUMapMode_Read, 0, (size_t)dl->readbackSize, info);
  }
  c->numDownloads = 0;
}

static void onWorkDone(WGPUQueueWorkDoneStatus status, WGPUStringView message, void *u1,
                       void *u2) {
  SDL_GPUFence *f = u1;
  (void)message;
  (void)u2;
  if (status != WGPUQueueWorkDoneStatus_Success) f->failed = true;
  f->outstanding--;
  fenceSettle(f);
}

void SDL_GenerateMipmapsForGPUTexture(SDL_GPUCommandBuffer *command_buffer,
                                      SDL_GPUTexture *texture) {
  (void)command_buffer;
  (void)texture;
  SDL_SetError("Mipmap generation is not available in the web GPU layer");
}

void SDL_BlitGPUTexture(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUBlitInfo *info) {
  (void)command_buffer;
  (void)info;
  SDL_SetError("Blits are not available in the web GPU layer");
}

/* ------------------------------------------------------------------ */
/* Fences and waiting                                                   */
/* ------------------------------------------------------------------ */

bool SDL_QueryGPUFence(SDL_GPUDevice *device, SDL_GPUFence *fence) {
  if (device == NULL || fence == NULL) return false;
  if (deviceLost(device)) return true; /* nothing will ever come */
  return fence->outstanding == 0;
}

/* How long a wait gives the browser to answer before it fails: long enough
   for the first use of many big pipelines, which a browser may build then. */
#define WEBSDL_WAIT_MOST_MS 120000.0

/* Lets the browser run for a moment, so that the answers it owes (work
   done, buffers mapped) can arrive, as SDL's WebGPU driver does when it
   waits. Only a page built with Asyncify can stop part-way through a frame
   like this; false where it cannot, or after WEBSDL_WAIT_MOST_MS. */
static bool waitAMoment(double since) {
  if (!emscripten_has_asyncify()) return false;
  if (emscripten_get_now() - since > WEBSDL_WAIT_MOST_MS) return false;
  emscripten_sleep(1);
  return true;
}

bool SDL_WaitForGPUFences(SDL_GPUDevice *device, bool wait_all,
                          SDL_GPUFence *const *fences, Uint32 num_fences) {
  if (device == NULL) return SDL_InvalidParamError("device");
  /* As SDL's own front end: no fences is done at once, and a NULL fence in
     the list is refused. */
  if (num_fences == 0) return true;
  if (fences == NULL) return SDL_InvalidParamError("fences");
  for (Uint32 i = 0; i < num_fences; i++) {
    if (fences[i] == NULL) return SDL_InvalidParamError("fences");
  }
  double since = emscripten_get_now();
  for (;;) {
    if (deviceLost(device)) return failLost();
    Uint32 done = 0;
    const SDL_GPUFence *failed = NULL;
    for (Uint32 i = 0; i < num_fences; i++) {
      if (fences[i]->outstanding == 0) {
        done++;
        if (fences[i]->failed && failed == NULL) failed = fences[i];
      }
    }
    if ((wait_all && done == num_fences) || (!wait_all && done > 0)) {
      /* Work WebGPU refused (or a download it could not map) is a failure
         of the wait, with the error set, as a device lost is. */
      if (failed != NULL) {
        return SDL_SetError("The GPU's work failed: %s",
                            failed->why[0] != '\0' ? failed->why : "WebGPU refused it");
      }
      return true;
    }
    if (!waitAMoment(since)) break;
  }
  return SDL_SetError("The GPU's work was not done in time, or this page cannot "
                      "wait for it; poll the fence with SDL_QueryGPUFence on "
                      "later frames");
}

void SDL_ReleaseGPUFence(SDL_GPUDevice *device, SDL_GPUFence *fence) {
  (void)device;
  if (fence == NULL) return;
  fence->userRefs = 0;
  fenceSettle(fence);
}

bool SDL_WaitForGPUIdle(SDL_GPUDevice *device) {
  if (device == NULL) return SDL_InvalidParamError("device");
  if (deviceLost(device)) return failLost();
  /* Work submitted runs in order and what it uses is kept until it is
     done, so only downloads still on their way are worth waiting for. */
  double since = emscripten_get_now();
  while (device->downloadsInFlight > 0) {
    if (deviceLost(device)) return failLost();
    if (!waitAMoment(since)) {
      return SDL_SetError("%d download(s) from the GPU were not done in time, "
                          "or this page cannot wait for them",
                          device->downloadsInFlight);
    }
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Not on the web                                                       */
/* ------------------------------------------------------------------ */

SDL_GPUComputePipeline *SDL_CreateGPUComputePipeline(
    SDL_GPUDevice *device, const SDL_GPUComputePipelineCreateInfo *createinfo) {
  (void)device;
  (void)createinfo;
  SDL_SetError("Compute is not available in the web GPU layer");
  return NULL;
}

void SDL_ReleaseGPUComputePipeline(SDL_GPUDevice *device,
                                   SDL_GPUComputePipeline *compute_pipeline) {
  (void)device;
  (void)compute_pipeline;
}

SDL_GPUComputePass *SDL_BeginGPUComputePass(
    SDL_GPUCommandBuffer *command_buffer,
    const SDL_GPUStorageTextureReadWriteBinding *storage_texture_bindings,
    Uint32 num_storage_texture_bindings,
    const SDL_GPUStorageBufferReadWriteBinding *storage_buffer_bindings,
    Uint32 num_storage_buffer_bindings) {
  (void)command_buffer;
  (void)storage_texture_bindings;
  (void)num_storage_texture_bindings;
  (void)storage_buffer_bindings;
  (void)num_storage_buffer_bindings;
  SDL_SetError("Compute is not available in the web GPU layer");
  return NULL;
}

void SDL_BindGPUComputePipeline(SDL_GPUComputePass *compute_pass,
                                SDL_GPUComputePipeline *compute_pipeline) {
  (void)compute_pass;
  (void)compute_pipeline;
}

void SDL_BindGPUComputeSamplers(SDL_GPUComputePass *compute_pass, Uint32 first_slot,
                                const SDL_GPUTextureSamplerBinding *texture_sampler_bindings,
                                Uint32 num_bindings) {
  (void)compute_pass;
  (void)first_slot;
  (void)texture_sampler_bindings;
  (void)num_bindings;
}

void SDL_BindGPUComputeStorageTextures(SDL_GPUComputePass *compute_pass, Uint32 first_slot,
                                       SDL_GPUTexture *const *storage_textures,
                                       Uint32 num_bindings) {
  (void)compute_pass;
  (void)first_slot;
  (void)storage_textures;
  (void)num_bindings;
}

void SDL_BindGPUComputeStorageBuffers(SDL_GPUComputePass *compute_pass, Uint32 first_slot,
                                      SDL_GPUBuffer *const *storage_buffers,
                                      Uint32 num_bindings) {
  (void)compute_pass;
  (void)first_slot;
  (void)storage_buffers;
  (void)num_bindings;
}

void SDL_DispatchGPUCompute(SDL_GPUComputePass *compute_pass, Uint32 groupcount_x,
                            Uint32 groupcount_y, Uint32 groupcount_z) {
  (void)compute_pass;
  (void)groupcount_x;
  (void)groupcount_y;
  (void)groupcount_z;
}

void SDL_DispatchGPUComputeIndirect(SDL_GPUComputePass *compute_pass, SDL_GPUBuffer *buffer,
                                    Uint32 offset) {
  (void)compute_pass;
  (void)buffer;
  (void)offset;
}

void SDL_EndGPUComputePass(SDL_GPUComputePass *compute_pass) { (void)compute_pass; }

static bool noSwapchain(void) {
  return SDL_SetError("The web GPU layer draws into no window; show a texture on the "
                      "page with webGpuPageShowTexture");
}

bool SDL_WindowSupportsGPUSwapchainComposition(
    SDL_GPUDevice *device, SDL_Window *window,
    SDL_GPUSwapchainComposition swapchain_composition) {
  (void)device;
  (void)window;
  (void)swapchain_composition;
  return noSwapchain();
}

bool SDL_WindowSupportsGPUPresentMode(SDL_GPUDevice *device, SDL_Window *window,
                                      SDL_GPUPresentMode present_mode) {
  (void)device;
  (void)window;
  (void)present_mode;
  return noSwapchain();
}

bool SDL_ClaimWindowForGPUDevice(SDL_GPUDevice *device, SDL_Window *window) {
  (void)device;
  (void)window;
  return noSwapchain();
}

void SDL_ReleaseWindowFromGPUDevice(SDL_GPUDevice *device, SDL_Window *window) {
  (void)device;
  (void)window;
}

bool SDL_SetGPUSwapchainParameters(SDL_GPUDevice *device, SDL_Window *window,
                                   SDL_GPUSwapchainComposition swapchain_composition,
                                   SDL_GPUPresentMode present_mode) {
  (void)device;
  (void)window;
  (void)swapchain_composition;
  (void)present_mode;
  return noSwapchain();
}

bool SDL_SetGPUAllowedFramesInFlight(SDL_GPUDevice *device,
                                     Uint32 allowed_frames_in_flight) {
  (void)device;
  if (allowed_frames_in_flight < 1 || allowed_frames_in_flight > 3) {
    return SDL_SetError("allowed_frames_in_flight must be 1 to 3");
  }
  return true;
}

SDL_GPUTextureFormat SDL_GetGPUSwapchainTextureFormat(SDL_GPUDevice *device,
                                                      SDL_Window *window) {
  (void)device;
  (void)window;
  noSwapchain();
  return SDL_GPU_TEXTUREFORMAT_INVALID;
}

bool SDL_AcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *command_buffer, SDL_Window *window,
                                    SDL_GPUTexture **swapchain_texture,
                                    Uint32 *swapchain_texture_width,
                                    Uint32 *swapchain_texture_height) {
  (void)command_buffer;
  (void)window;
  if (swapchain_texture) *swapchain_texture = NULL;
  if (swapchain_texture_width) *swapchain_texture_width = 0;
  if (swapchain_texture_height) *swapchain_texture_height = 0;
  return noSwapchain();
}

bool SDL_WaitForGPUSwapchain(SDL_GPUDevice *device, SDL_Window *window) {
  (void)device;
  (void)window;
  return noSwapchain();
}

bool SDL_WaitAndAcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *command_buffer,
                                           SDL_Window *window,
                                           SDL_GPUTexture **swapchain_texture,
                                           Uint32 *swapchain_texture_width,
                                           Uint32 *swapchain_texture_height) {
  return SDL_AcquireGPUSwapchainTexture(command_buffer, window, swapchain_texture,
                                        swapchain_texture_width, swapchain_texture_height);
}

/* ------------------------------------------------------------------ */
/* Format helpers                                                       */
/* ------------------------------------------------------------------ */

Uint32 SDL_GPUTextureFormatTexelBlockSize(SDL_GPUTextureFormat format) {
  FormatInfo fi = formatInfo(format);
  if (format >= SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM) return 16;
  return fi.bytes;
}

Uint32 SDL_CalculateGPUTextureFormatSize(SDL_GPUTextureFormat format, Uint32 width,
                                         Uint32 height, Uint32 depth_or_layer_count) {
  FormatInfo fi = formatInfo(format);
  Uint32 block = fi.block;
  Uint32 bytes = fi.bytes;
  if (format >= SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM) {
    SDL_SetError("ASTC sizes are not worked out in the web GPU layer");
    return 0;
  }
  Uint32 across = (width + block - 1) / block;
  Uint32 down = (height + block - 1) / block;
  return across * down * bytes * depth_or_layer_count;
}

SDL_PixelFormat SDL_GetPixelFormatFromGPUTextureFormat(SDL_GPUTextureFormat format) {
  switch (format) {
  case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM: return SDL_PIXELFORMAT_ABGR8888;
  case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM: return SDL_PIXELFORMAT_ARGB8888;
  case SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM: return SDL_PIXELFORMAT_RGB565;
  case SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM: return SDL_PIXELFORMAT_ARGB1555;
  case SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM: return SDL_PIXELFORMAT_ARGB4444;
  case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM: return SDL_PIXELFORMAT_ABGR2101010;
  case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM: return SDL_PIXELFORMAT_RGBA64;
  case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT: return SDL_PIXELFORMAT_RGBA64_FLOAT;
  case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT: return SDL_PIXELFORMAT_RGBA128_FLOAT;
  default: return SDL_PIXELFORMAT_UNKNOWN;
  }
}

SDL_GPUTextureFormat SDL_GetGPUTextureFormatFromPixelFormat(SDL_PixelFormat format) {
  switch (format) {
  case SDL_PIXELFORMAT_ABGR8888: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  case SDL_PIXELFORMAT_ARGB8888: return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
  case SDL_PIXELFORMAT_RGB565: return SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM;
  case SDL_PIXELFORMAT_ARGB1555: return SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM;
  case SDL_PIXELFORMAT_ARGB4444: return SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM;
  case SDL_PIXELFORMAT_ABGR2101010: return SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM;
  case SDL_PIXELFORMAT_RGBA64: return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM;
  case SDL_PIXELFORMAT_RGBA64_FLOAT: return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
  case SDL_PIXELFORMAT_RGBA128_FLOAT: return SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
  default: return SDL_GPU_TEXTUREFORMAT_INVALID;
  }
}

/* ------------------------------------------------------------------ */
/* For the page code (sdl_gpu_web_internal.h)                          */
/* ------------------------------------------------------------------ */

WGPUDevice webSdlGpuDeviceHandle(SDL_GPUDevice *device) {
  if (device == NULL || deviceLost(device)) return NULL;
  return device->device;
}

WGPUTextureView webSdlGpuTextureSampleView(SDL_GPUTexture *texture) {
  if (texture == NULL || texture->depth || texture->samples > 1 ||
      !(texture->info.usage & SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
    return NULL;
  }
  return sampleView(texture, WGPUTextureViewDimension_2D);
}

void webSdlGpuTextureSize(SDL_GPUTexture *texture, Uint32 *width, Uint32 *height) {
  if (width) *width = texture ? texture->info.width : 0;
  if (height) *height = texture ? texture->info.height : 0;
}

void webSdlGpuBackgroundPipelines(WebSdlGpuBackground *out) {
  if (out != NULL) *out = s_background;
}

void webSdlGpuCounts(SDL_GPUDevice *device, int *uniformBlocks, int *bindGroups,
                     int *commandBuffers) {
  int groups = 0;
  if (device != NULL) {
    for (int i = 0; i < WEBSDL_GROUP_CACHE; i++) {
      if (device->groups[i].group != NULL) groups++;
    }
  }
  if (uniformBlocks) *uniformBlocks = device ? device->blocksMade : 0;
  if (bindGroups) *bindGroups = groups;
  if (commandBuffers) *commandBuffers = device ? device->commandBuffersMade : 0;
}

/* ------------------------------------------------------------------ */
/* SDL's 2D renderer and GPU pictures                                   */
/* ------------------------------------------------------------------ */

#undef SDL_CreateTextureWithProperties
extern SDL_DECLSPEC SDL_Texture *SDLCALL SDL_CreateTextureWithProperties(SDL_Renderer *renderer,
                                                                        SDL_PropertiesID props);

SDL_Texture *WebSDL_CreateTextureWithProperties(SDL_Renderer *renderer, SDL_PropertiesID props) {
  SDL_GPUTexture *gpu =
      SDL_GetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, NULL);
  if (gpu == NULL) return SDL_CreateTextureWithProperties(renderer, props);
  SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 1, 1);
  if (t != NULL &&
      !SDL_SetPointerProperty(SDL_GetTextureProperties(t), WEBSDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,
                              gpu)) {
    SDL_DestroyTexture(t);
    t = NULL;
  }
  return t;
}
