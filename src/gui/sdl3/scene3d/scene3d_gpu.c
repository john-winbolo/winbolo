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
 *Name:          Scene3D GPU
 *Filename:      scene3d_gpu.c
 *Purpose:
 *  The 3D view's drawer on the SDL3 GPU API. See
 *  scene3d_gpu.h for the calls and scene3d_types.h for the
 *  world space, matrix and winding rules they follow.
 *********************************************************/

#include "scene3d_gpu.h"

#include <stddef.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include "scene3d_camera.h"
#include "scene3d_shaders.inc"

/* Pipelines are picked by the draw's flags: bit 0 two-sided, bit 1 blend. */
#define SCENE3D_PIPELINE_COUNT 4

#define SCENE3D_COLOUR_FORMAT SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM

/* The vertex shader's cbuffer, byte for byte. */
typedef struct Scene3dVertexUniforms {
  float viewProj[16];
  float model[16];
} Scene3dVertexUniforms;

/* The fragment shader's cbuffer, byte for byte. */
typedef struct Scene3dFragmentUniforms {
  float lightDir[4];
  float lightColour[4];
  float ambient[4];
  float fogColour[4];
  float cameraPos[4];
  float params[4]; /* fog start, fog end, alpha cutoff, haze */
  float shadow[4]; /* strength, one shadow map texel in uv, time, unused */
  float shadowViewProj[16];
} Scene3dFragmentUniforms;

/* The shadow map is square, this many pixels a side. */
#define SCENE3D_SHADOW_MAP_SIZE 2048

struct Scene3dGpu {
  SDL_GPUDevice           *device;
  SDL_GPUGraphicsPipeline *pipelines[SCENE3D_PIPELINE_COUNT];
  SDL_GPUSampler          *samplerNearest;
  SDL_GPUSampler          *samplerLinear;
  SDL_GPUSampler          *samplerAtlas; /* nearest, blending between sizes */
  SDL_GPUTexture          *white; /* bound where a draw has no texture */
  /* Shadows. All NULL on a device with no depth format that can be both
   * drawn to and sampled; frames then draw without them. */
  SDL_GPUGraphicsPipeline *shadowPipeline;
  SDL_GPUTexture          *shadowMap;
  SDL_GPUTextureFormat     shadowFormat;
  SDL_GPUTextureFormat     depthFormat;
  SDL_GPUSampleCount       sampleCount;

  /* The frame in progress, between FrameBegin and FrameEnd. */
  SDL_GPUCommandBuffer   *cmd;
  SDL_GPURenderPass      *pass;
  Scene3dVertexUniforms   vertexUniforms;
  Scene3dFragmentUniforms fragmentUniforms;
  int                     boundPipeline;
  /* The same frame as the light sees it, recorded beside the frame itself
   * and handed to the GPU first. NULL in a frame with no shadows. */
  SDL_GPUCommandBuffer   *shadowCmd;
  SDL_GPURenderPass      *shadowPass;
  Scene3dVertexUniforms   shadowVertexUniforms;
  Scene3dFragmentUniforms shadowFragmentUniforms;
  /* What is blended once the solid picture is done: the see-through part of
   * each mesh drawn this frame and every draw that asked for blending. */
  struct Scene3dKept     *kept;
  int                     keptCount;
  int                     keptCap;
  float                   cameraPos[3];
  float                   planes[6][4]; /* the picture's six sides, each with
                                           its inside where the value is
                                           positive */
  float                   shadowRadius; /* what the shadow map covers */
  Scene3dGpuStats         stats; /* the frame in progress, then the last one */
};

/* One blended draw waiting for the frame's end. */
typedef struct Scene3dKept {
  Scene3dGpuDraw draw;
  Uint32         first, count; /* the indices of the mesh to draw */
  float          rank;         /* bigger is drawn sooner */
} Scene3dKept;

struct Scene3dGpuMesh {
  SDL_GPUBuffer *vertexBuffer;
  SDL_GPUBuffer *indexBuffer;
  Uint32         vertexBytes; /* buffer sizes, not what is in use */
  Uint32         indexBytes;
  Uint32         indexCount;
  Uint32         solidCount;  /* the first this many indices are the solid
                                 triangles; the rest are blended */
  float          centre[3];   /* a ball round every vertex, in the mesh's */
  float          radius;      /* own space, for leaving out what cannot show */
};

struct Scene3dGpuTexture {
  SDL_GPUTexture *texture;
  SDL_GPUSampler *sampler; /* one of the drawer's; not owned */
};

struct Scene3dGpuTarget {
  SDL_GPUTexture *colour;     /* single sample; what readers take */
  SDL_GPUTexture *msaaColour; /* NULL without multisampling */
  SDL_GPUTexture *depth;
  int             width;
  int             height;
};

static int scene3dSampleCountNumber(SDL_GPUSampleCount count) {
  switch (count) {
    case SDL_GPU_SAMPLECOUNT_2: return 2;
    case SDL_GPU_SAMPLECOUNT_4: return 4;
    case SDL_GPU_SAMPLECOUNT_8: return 8;
    default:                    return 1;
  }
}

/* Copies bytes into a GPU buffer or texture through a transfer buffer, in a
 * command buffer of its own so it can run in the middle of a frame. Exactly
 * one of buffer and texture is set. */
static bool scene3dUpload(Scene3dGpu *gpu, const void *bytes, Uint32 size,
                          SDL_GPUBuffer *buffer, SDL_GPUTexture *texture,
                          Uint32 width, Uint32 height, Uint32 mipLevel) {
  SDL_GPUTransferBufferCreateInfo tbInfo;
  SDL_zero(tbInfo);
  tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  tbInfo.size = size;
  SDL_GPUTransferBuffer *transfer =
      SDL_CreateGPUTransferBuffer(gpu->device, &tbInfo);
  if (transfer == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: transfer buffer: %s",
                 SDL_GetError());
    return false;
  }
  void *mapped = SDL_MapGPUTransferBuffer(gpu->device, transfer, false);
  if (mapped == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: map transfer buffer: %s",
                 SDL_GetError());
    SDL_ReleaseGPUTransferBuffer(gpu->device, transfer);
    return false;
  }
  SDL_memcpy(mapped, bytes, size);
  SDL_UnmapGPUTransferBuffer(gpu->device, transfer);

  bool ok = false;
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  if (cmd != NULL) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    if (buffer != NULL) {
      SDL_GPUTransferBufferLocation src;
      SDL_GPUBufferRegion dst;
      SDL_zero(src);
      SDL_zero(dst);
      src.transfer_buffer = transfer;
      dst.buffer = buffer;
      dst.size = size;
      /* Cycling gives the buffer fresh storage when a frame already
       * submitted still reads the old contents. */
      SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    } else {
      SDL_GPUTextureTransferInfo src;
      SDL_GPUTextureRegion dst;
      SDL_zero(src);
      SDL_zero(dst);
      src.transfer_buffer = transfer;
      dst.texture = texture;
      dst.mip_level = mipLevel;
      dst.w = width;
      dst.h = height;
      dst.d = 1;
      SDL_UploadToGPUTexture(copy, &src, &dst, false);
    }
    SDL_EndGPUCopyPass(copy);
    ok = SDL_SubmitGPUCommandBuffer(cmd);
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: upload: %s",
                 SDL_GetError());
  }
  SDL_ReleaseGPUTransferBuffer(gpu->device, transfer);
  return ok;
}

static SDL_GPUShader *scene3dCreateShader(SDL_GPUDevice *device,
                                          SDL_GPUShaderFormat format,
                                          SDL_GPUShaderStage stage) {
  SDL_GPUShaderCreateInfo info;
  SDL_zero(info);
  bool spirv = (format == SDL_GPU_SHADERFORMAT_SPIRV);
  if (stage == SDL_GPU_SHADERSTAGE_VERTEX) {
    info.code = spirv ? kScene3dVertSpirv : kScene3dVertDxil;
    info.code_size = spirv ? sizeof kScene3dVertSpirv : sizeof kScene3dVertDxil;
    info.num_uniform_buffers = 1;
  } else {
    info.code = spirv ? kScene3dFragSpirv : kScene3dFragDxil;
    info.code_size = spirv ? sizeof kScene3dFragSpirv : sizeof kScene3dFragDxil;
    info.num_samplers = 2;
    info.num_uniform_buffers = 1;
  }
  info.entrypoint = "main";
  info.format = format;
  info.stage = stage;
  SDL_GPUShader *shader = SDL_CreateGPUShader(device, &info);
  if (shader == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: shader: %s",
                 SDL_GetError());
  }
  return shader;
}

/* shadow makes the pipeline that draws depth alone into the shadow map. */
static SDL_GPUGraphicsPipeline *scene3dCreatePipeline(
    Scene3dGpu *gpu, SDL_GPUShader *vertex, SDL_GPUShader *fragment,
    uint32_t flags, bool shadow) {
  SDL_GPUVertexBufferDescription bufferDesc;
  SDL_zero(bufferDesc);
  bufferDesc.slot = 0;
  bufferDesc.pitch = sizeof(Scene3dVertex);
  bufferDesc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

  SDL_GPUVertexAttribute attrs[4];
  SDL_zeroa(attrs);
  attrs[0].location = 0;
  attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
  attrs[0].offset = offsetof(Scene3dVertex, pos);
  attrs[1].location = 1;
  attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
  attrs[1].offset = offsetof(Scene3dVertex, normal);
  attrs[2].location = 2;
  attrs[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attrs[2].offset = offsetof(Scene3dVertex, uv);
  attrs[3].location = 3;
  attrs[3].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
  attrs[3].offset = offsetof(Scene3dVertex, rgba);

  SDL_GPUColorTargetDescription colourDesc;
  SDL_zero(colourDesc);
  colourDesc.format = SCENE3D_COLOUR_FORMAT;
  if (flags & SCENE3D_DRAW_BLEND) {
    colourDesc.blend_state.enable_blend = true;
    colourDesc.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    colourDesc.blend_state.dst_color_blendfactor =
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colourDesc.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    colourDesc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    colourDesc.blend_state.dst_alpha_blendfactor =
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colourDesc.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
  }

  SDL_GPUGraphicsPipelineCreateInfo info;
  SDL_zero(info);
  info.vertex_shader = vertex;
  info.fragment_shader = fragment;
  info.vertex_input_state.vertex_buffer_descriptions = &bufferDesc;
  info.vertex_input_state.num_vertex_buffers = 1;
  info.vertex_input_state.vertex_attributes = attrs;
  info.vertex_input_state.num_vertex_attributes = SDL_arraysize(attrs);
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = (flags & SCENE3D_DRAW_TWO_SIDED)
                                        ? SDL_GPU_CULLMODE_NONE
                                        : SDL_GPU_CULLMODE_BACK;
  /* scene3d_types.h: a front face is counter-clockwise seen from outside. */
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.rasterizer_state.enable_depth_clip = true;
  info.multisample_state.sample_count = gpu->sampleCount;
  info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
  info.depth_stencil_state.enable_depth_test = true;
  info.depth_stencil_state.enable_depth_write = !(flags & SCENE3D_DRAW_BLEND);
  info.target_info.color_target_descriptions = &colourDesc;
  info.target_info.num_color_targets = 1;
  info.target_info.depth_stencil_format = gpu->depthFormat;
  info.target_info.has_depth_stencil_target = true;
  if (shadow) {
    /* Both sides of every face cast, and depth is pushed away from the
     * light a little so a lit face does not shadow itself. */
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.enable_depth_bias = true;
    info.rasterizer_state.depth_bias_constant_factor = 1.5f;
    info.rasterizer_state.depth_bias_slope_factor = 2.0f;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = NULL;
    info.target_info.num_color_targets = 0;
    info.target_info.depth_stencil_format = gpu->shadowFormat;
  }

  SDL_GPUGraphicsPipeline *pipeline =
      SDL_CreateGPUGraphicsPipeline(gpu->device, &info);
  if (pipeline == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: pipeline %u: %s",
                 (unsigned)flags, SDL_GetError());
  }
  return pipeline;
}

Scene3dGpu *scene3dGpuCreate(SDL_GPUDevice *device, int msaaSamples) {
  if (device == NULL) {
    return NULL;
  }

  SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device);
  SDL_GPUShaderFormat format;
  if (formats & SDL_GPU_SHADERFORMAT_SPIRV) {
    format = SDL_GPU_SHADERFORMAT_SPIRV;
  } else if (formats & SDL_GPU_SHADERFORMAT_DXIL) {
    format = SDL_GPU_SHADERFORMAT_DXIL;
  } else {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: GPU driver %s takes neither SPIR-V nor DXIL shaders",
                 SDL_GetGPUDeviceDriver(device));
    return NULL;
  }

  Scene3dGpu *gpu = SDL_calloc(1, sizeof *gpu);
  if (gpu == NULL) {
    return NULL;
  }
  gpu->device = device;

  gpu->depthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
  if (!SDL_GPUTextureSupportsFormat(device, gpu->depthFormat,
                                    SDL_GPU_TEXTURETYPE_2D,
                                    SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
    gpu->depthFormat = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
  }

  SDL_GPUSampleCount count = SDL_GPU_SAMPLECOUNT_1;
  if (msaaSamples >= 8) {
    count = SDL_GPU_SAMPLECOUNT_8;
  } else if (msaaSamples >= 4) {
    count = SDL_GPU_SAMPLECOUNT_4;
  } else if (msaaSamples >= 2) {
    count = SDL_GPU_SAMPLECOUNT_2;
  }
  while (count != SDL_GPU_SAMPLECOUNT_1 &&
         !(SDL_GPUTextureSupportsSampleCount(device, SCENE3D_COLOUR_FORMAT,
                                             count) &&
           SDL_GPUTextureSupportsSampleCount(device, gpu->depthFormat,
                                             count))) {
    count = (SDL_GPUSampleCount)(count - 1);
  }
  gpu->sampleCount = count;

  SDL_GPUShader *vertex =
      scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_VERTEX);
  SDL_GPUShader *fragment =
      scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_FRAGMENT);
  bool ok = (vertex != NULL && fragment != NULL);
  for (uint32_t i = 0; ok && i < SCENE3D_PIPELINE_COUNT; i++) {
    gpu->pipelines[i] = scene3dCreatePipeline(gpu, vertex, fragment, i, false);
    ok = (gpu->pipelines[i] != NULL);
  }

  /* The shadow map: a depth image the light draws into and the frame reads.
   * Without a format that does both there are no shadows. */
  static const SDL_GPUTextureFormat shadowFormats[] = {
      SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D16_UNORM};
  gpu->shadowFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
  for (size_t i = 0; ok && i < SDL_arraysize(shadowFormats); i++) {
    if (SDL_GPUTextureSupportsFormat(
            device, shadowFormats[i], SDL_GPU_TEXTURETYPE_2D,
            SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET |
                SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
      gpu->shadowFormat = shadowFormats[i];
      break;
    }
  }
  if (ok && gpu->shadowFormat != SDL_GPU_TEXTUREFORMAT_INVALID) {
    SDL_GPUTextureCreateInfo mapInfo;
    SDL_zero(mapInfo);
    mapInfo.type = SDL_GPU_TEXTURETYPE_2D;
    mapInfo.format = gpu->shadowFormat;
    mapInfo.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET |
                    SDL_GPU_TEXTUREUSAGE_SAMPLER;
    mapInfo.width = SCENE3D_SHADOW_MAP_SIZE;
    mapInfo.height = SCENE3D_SHADOW_MAP_SIZE;
    mapInfo.layer_count_or_depth = 1;
    mapInfo.num_levels = 1;
    gpu->shadowMap = SDL_CreateGPUTexture(device, &mapInfo);
    gpu->shadowPipeline =
        gpu->shadowMap != NULL
            ? scene3dCreatePipeline(gpu, vertex, fragment, 0, true)
            : NULL;
    if (gpu->shadowPipeline == NULL) {
      SDL_ReleaseGPUTexture(device, gpu->shadowMap);
      gpu->shadowMap = NULL;
    }
  }
  /* A pipeline keeps what it needs of its shaders. */
  SDL_ReleaseGPUShader(device, vertex);
  SDL_ReleaseGPUShader(device, fragment);

  if (ok) {
    SDL_GPUSamplerCreateInfo samplerInfo;
    SDL_zero(samplerInfo);
    samplerInfo.min_filter = SDL_GPU_FILTER_NEAREST;
    samplerInfo.mag_filter = SDL_GPU_FILTER_NEAREST;
    samplerInfo.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    samplerInfo.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    samplerInfo.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    samplerInfo.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    gpu->samplerNearest = SDL_CreateGPUSampler(device, &samplerInfo);
    samplerInfo.min_filter = SDL_GPU_FILTER_LINEAR;
    samplerInfo.mag_filter = SDL_GPU_FILTER_LINEAR;
    gpu->samplerLinear = SDL_CreateGPUSampler(device, &samplerInfo);
    /* A tile sheet: the nearest pixel of the two nearest sizes, mixed. */
    samplerInfo.min_filter = SDL_GPU_FILTER_NEAREST;
    samplerInfo.mag_filter = SDL_GPU_FILTER_NEAREST;
    samplerInfo.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    samplerInfo.max_lod = 16.0f;
    gpu->samplerAtlas = SDL_CreateGPUSampler(device, &samplerInfo);

    SDL_GPUTextureCreateInfo texInfo;
    SDL_zero(texInfo);
    texInfo.type = SDL_GPU_TEXTURETYPE_2D;
    texInfo.format = SCENE3D_COLOUR_FORMAT;
    texInfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texInfo.width = 1;
    texInfo.height = 1;
    texInfo.layer_count_or_depth = 1;
    texInfo.num_levels = 1;
    gpu->white = SDL_CreateGPUTexture(device, &texInfo);

    static const Uint8 whitePixel[4] = {255, 255, 255, 255};
    ok = (gpu->samplerNearest != NULL && gpu->samplerLinear != NULL &&
          gpu->samplerAtlas != NULL && gpu->white != NULL &&
          scene3dUpload(gpu, whitePixel, sizeof whitePixel, NULL, gpu->white,
                        1, 1, 0));
    if (!ok) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: samplers: %s",
                   SDL_GetError());
    }
  }

  if (!ok) {
    scene3dGpuDestroy(gpu);
    return NULL;
  }
  return gpu;
}

void scene3dGpuDestroy(Scene3dGpu *gpu) {
  if (gpu == NULL) {
    return;
  }
  for (int i = 0; i < SCENE3D_PIPELINE_COUNT; i++) {
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->pipelines[i]);
  }
  SDL_ReleaseGPUSampler(gpu->device, gpu->samplerNearest);
  SDL_ReleaseGPUSampler(gpu->device, gpu->samplerLinear);
  SDL_ReleaseGPUSampler(gpu->device, gpu->samplerAtlas);
  SDL_ReleaseGPUTexture(gpu->device, gpu->white);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->shadowPipeline);
  SDL_ReleaseGPUTexture(gpu->device, gpu->shadowMap);
  SDL_free(gpu->kept);
  SDL_free(gpu);
}

int scene3dGpuSamples(const Scene3dGpu *gpu) {
  return gpu != NULL ? scene3dSampleCountNumber(gpu->sampleCount) : 1;
}

/* Makes one of a mesh's two buffers at least `needed` bytes, with room to
 * grow so a mesh that gains a few triangles does not reallocate each time. */
static bool scene3dMeshReserve(Scene3dGpu *gpu, SDL_GPUBuffer **buffer,
                               Uint32 *capacity, Uint32 needed,
                               SDL_GPUBufferUsageFlags usage) {
  if (needed <= *capacity) {
    return true;
  }
  SDL_GPUBufferCreateInfo info;
  SDL_zero(info);
  info.usage = usage;
  info.size = needed + needed / 4;
  SDL_GPUBuffer *grown = SDL_CreateGPUBuffer(gpu->device, &info);
  if (grown == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: mesh buffer: %s",
                 SDL_GetError());
    return false;
  }
  /* A frame already submitted keeps the old buffer alive until it is done. */
  SDL_ReleaseGPUBuffer(gpu->device, *buffer);
  *buffer = grown;
  *capacity = info.size;
  return true;
}

bool scene3dGpuMeshUpdate(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh,
                          const Scene3dMesh *mesh) {
  if (gpu == NULL || gpuMesh == NULL || mesh == NULL) {
    return false;
  }
  gpuMesh->indexCount = 0;
  if (mesh->vertCount == 0 || mesh->indexCount == 0) {
    return true;
  }
  Uint32 vertexBytes = mesh->vertCount * (Uint32)sizeof(Scene3dVertex);
  Uint32 indexBytes = mesh->indexCount * (Uint32)sizeof(uint32_t);
  if (!scene3dMeshReserve(gpu, &gpuMesh->vertexBuffer, &gpuMesh->vertexBytes,
                          vertexBytes, SDL_GPU_BUFFERUSAGE_VERTEX) ||
      !scene3dMeshReserve(gpu, &gpuMesh->indexBuffer, &gpuMesh->indexBytes,
                          indexBytes, SDL_GPU_BUFFERUSAGE_INDEX)) {
    return false;
  }
  /* Solid triangles first, then the see-through ones, each kind in the
   * order the mesh has them. */
  uint32_t *ordered = SDL_malloc(indexBytes);
  if (ordered == NULL) {
    return false;
  }
  Uint32 solid = 0, total = 0;
  for (int pass = 0; pass < 2; pass++) {
    for (Uint32 i = 0; i + 2 < mesh->indexCount; i += 3) {
      const uint32_t *t = &mesh->indices[i];
      bool clear = t[0] >= mesh->vertCount || t[1] >= mesh->vertCount ||
                   t[2] >= mesh->vertCount ||
                   mesh->verts[t[0]].rgba[3] < 255 ||
                   mesh->verts[t[1]].rgba[3] < 255 ||
                   mesh->verts[t[2]].rgba[3] < 255;
      if (clear == (pass == 1)) {
        ordered[total++] = t[0];
        ordered[total++] = t[1];
        ordered[total++] = t[2];
      }
    }
    if (pass == 0) {
      solid = total;
    }
  }
  bool ok = scene3dUpload(gpu, mesh->verts, vertexBytes, gpuMesh->vertexBuffer,
                          NULL, 0, 0, 0) &&
            scene3dUpload(gpu, ordered, total * (Uint32)sizeof(uint32_t),
                          gpuMesh->indexBuffer, NULL, 0, 0, 0);
  SDL_free(ordered);
  if (!ok) {
    return false;
  }
  gpuMesh->indexCount = total;
  gpuMesh->solidCount = solid;

  float lo[3], hi[3];
  for (int k = 0; k < 3; k++) {
    lo[k] = hi[k] = mesh->verts[0].pos[k];
  }
  for (Uint32 i = 1; i < mesh->vertCount; i++) {
    for (int k = 0; k < 3; k++) {
      float v = mesh->verts[i].pos[k];
      if (v < lo[k]) lo[k] = v;
      if (v > hi[k]) hi[k] = v;
    }
  }
  float square = 0.0f;
  for (int k = 0; k < 3; k++) {
    gpuMesh->centre[k] = (lo[k] + hi[k]) * 0.5f;
    square += (hi[k] - lo[k]) * (hi[k] - lo[k]) * 0.25f;
  }
  gpuMesh->radius = SDL_sqrtf(square);
  return true;
}

Scene3dGpuMesh *scene3dGpuMeshCreate(Scene3dGpu *gpu, const Scene3dMesh *mesh) {
  if (gpu == NULL || mesh == NULL) {
    return NULL;
  }
  Scene3dGpuMesh *gpuMesh = SDL_calloc(1, sizeof *gpuMesh);
  if (gpuMesh == NULL) {
    return NULL;
  }
  if (!scene3dGpuMeshUpdate(gpu, gpuMesh, mesh)) {
    scene3dGpuMeshDestroy(gpu, gpuMesh);
    return NULL;
  }
  return gpuMesh;
}

void scene3dGpuMeshDestroy(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh) {
  if (gpu == NULL || gpuMesh == NULL) {
    return;
  }
  SDL_ReleaseGPUBuffer(gpu->device, gpuMesh->vertexBuffer);
  SDL_ReleaseGPUBuffer(gpu->device, gpuMesh->indexBuffer);
  SDL_free(gpuMesh);
}

/* Halves a picture: each pixel of dst is the mean of a 2x2 block of src,
 * colours weighted by alpha so that clear pixels add no colour. */
static void scene3dHalve(uint8_t *dst, const uint8_t *src, int srcW, int srcH) {
  int dstW = srcW / 2, dstH = srcH / 2;
  for (int y = 0; y < dstH; y++) {
    for (int x = 0; x < dstW; x++) {
      unsigned sum[3] = {0, 0, 0}, alpha = 0;
      for (int k = 0; k < 4; k++) {
        const uint8_t *px =
            &src[((size_t)(y * 2 + (k >> 1)) * (size_t)srcW +
                  (size_t)(x * 2 + (k & 1))) * 4];
        sum[0] += (unsigned)px[0] * px[3];
        sum[1] += (unsigned)px[1] * px[3];
        sum[2] += (unsigned)px[2] * px[3];
        alpha += px[3];
      }
      uint8_t *out = &dst[((size_t)y * (size_t)dstW + (size_t)x) * 4];
      for (int c = 0; c < 3; c++) {
        out[c] = alpha > 0 ? (uint8_t)((sum[c] + alpha / 2) / alpha) : 0;
      }
      out[3] = (uint8_t)((alpha + 2) / 4);
    }
  }
}

/* A texture with `levels` sizes, each half the one before, made here from
 * the full-size pixels. */
static Scene3dGpuTexture *scene3dTextureCreateLevels(Scene3dGpu *gpu,
                                                     const uint8_t *rgba,
                                                     int width, int height,
                                                     int levels,
                                                     SDL_GPUSampler *sampler) {
  if (gpu == NULL || rgba == NULL || width <= 0 || height <= 0) {
    return NULL;
  }
  Scene3dGpuTexture *texture = SDL_calloc(1, sizeof *texture);
  if (texture == NULL) {
    return NULL;
  }
  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = SCENE3D_COLOUR_FORMAT;
  info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = (Uint32)width;
  info.height = (Uint32)height;
  info.layer_count_or_depth = 1;
  info.num_levels = (Uint32)levels;
  texture->texture = SDL_CreateGPUTexture(gpu->device, &info);
  texture->sampler = sampler;
  bool ok = texture->texture != NULL &&
            scene3dUpload(gpu, rgba, (Uint32)width * (Uint32)height * 4, NULL,
                          texture->texture, (Uint32)width, (Uint32)height, 0);
  if (ok && levels > 1) {
    /* Two buffers, each level made from the one before. */
    uint8_t *a = SDL_malloc((size_t)width * (size_t)height);
    uint8_t *b = SDL_malloc((size_t)width * (size_t)height / 4);
    const uint8_t *from = rgba;
    int w = width, h = height;
    ok = (a != NULL && b != NULL);
    for (int level = 1; ok && level < levels; level++) {
      uint8_t *to = (level & 1) ? a : b;
      scene3dHalve(to, from, w, h);
      w /= 2;
      h /= 2;
      ok = scene3dUpload(gpu, to, (Uint32)w * (Uint32)h * 4, NULL,
                         texture->texture, (Uint32)w, (Uint32)h,
                         (Uint32)level);
      from = to;
    }
    SDL_free(a);
    SDL_free(b);
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: texture %dx%d: %s", width,
                 height, SDL_GetError());
    scene3dGpuTextureDestroy(gpu, texture);
    return NULL;
  }
  return texture;
}

Scene3dGpuTexture *scene3dGpuTextureCreate(Scene3dGpu *gpu,
                                           const uint8_t *rgba, int width,
                                           int height, bool smooth) {
  if (gpu == NULL) {
    return NULL;
  }
  return scene3dTextureCreateLevels(
      gpu, rgba, width, height, 1,
      smooth ? gpu->samplerLinear : gpu->samplerNearest);
}

Scene3dGpuTexture *scene3dGpuTextureCreateAtlas(Scene3dGpu *gpu,
                                                const uint8_t *rgba, int width,
                                                int height, int cellSize) {
  if (gpu == NULL) {
    return NULL;
  }
  /* One level for each halving of a tile, down to a single pixel. */
  int levels = 1;
  if (cellSize > 1 && (cellSize & (cellSize - 1)) == 0 && width > 0 &&
      height > 0 && width % cellSize == 0 && height % cellSize == 0) {
    for (int size = cellSize; size > 1; size /= 2) {
      levels++;
    }
  }
  return scene3dTextureCreateLevels(
      gpu, rgba, width, height, levels,
      levels > 1 ? gpu->samplerAtlas : gpu->samplerNearest);
}

void scene3dGpuTextureDestroy(Scene3dGpu *gpu, Scene3dGpuTexture *texture) {
  if (gpu == NULL || texture == NULL) {
    return;
  }
  SDL_ReleaseGPUTexture(gpu->device, texture->texture);
  SDL_free(texture);
}

Scene3dGpuTarget *scene3dGpuTargetCreate(Scene3dGpu *gpu, int width,
                                         int height) {
  if (gpu == NULL || width <= 0 || height <= 0) {
    return NULL;
  }
  Scene3dGpuTarget *target = SDL_calloc(1, sizeof *target);
  if (target == NULL) {
    return NULL;
  }
  target->width = width;
  target->height = height;

  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = SCENE3D_COLOUR_FORMAT;
  info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = (Uint32)width;
  info.height = (Uint32)height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  target->colour = SDL_CreateGPUTexture(gpu->device, &info);

  bool ok = (target->colour != NULL);
  if (ok && gpu->sampleCount != SDL_GPU_SAMPLECOUNT_1) {
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.sample_count = gpu->sampleCount;
    target->msaaColour = SDL_CreateGPUTexture(gpu->device, &info);
    ok = (target->msaaColour != NULL);
  }
  if (ok) {
    info.format = gpu->depthFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.sample_count = gpu->sampleCount;
    target->depth = SDL_CreateGPUTexture(gpu->device, &info);
    ok = (target->depth != NULL);
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: target %dx%d: %s", width,
                 height, SDL_GetError());
    scene3dGpuTargetDestroy(gpu, target);
    return NULL;
  }
  return target;
}

void scene3dGpuTargetDestroy(Scene3dGpu *gpu, Scene3dGpuTarget *target) {
  if (gpu == NULL || target == NULL) {
    return;
  }
  SDL_ReleaseGPUTexture(gpu->device, target->colour);
  SDL_ReleaseGPUTexture(gpu->device, target->msaaColour);
  SDL_ReleaseGPUTexture(gpu->device, target->depth);
  SDL_free(target);
}

int scene3dGpuTargetWidth(const Scene3dGpuTarget *target) {
  return target != NULL ? target->width : 0;
}

int scene3dGpuTargetHeight(const Scene3dGpuTarget *target) {
  return target != NULL ? target->height : 0;
}

SDL_GPUTexture *scene3dGpuTargetColourTexture(const Scene3dGpuTarget *target) {
  return target != NULL ? target->colour : NULL;
}

bool scene3dGpuTargetReadPixels(Scene3dGpu *gpu,
                                const Scene3dGpuTarget *target,
                                uint8_t *rgbaOut) {
  if (gpu == NULL || target == NULL || rgbaOut == NULL) {
    return false;
  }
  Uint32 size = (Uint32)target->width * (Uint32)target->height * 4;
  SDL_GPUTransferBufferCreateInfo tbInfo;
  SDL_zero(tbInfo);
  tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  tbInfo.size = size;
  SDL_GPUTransferBuffer *transfer =
      SDL_CreateGPUTransferBuffer(gpu->device, &tbInfo);
  if (transfer == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: read pixels: %s",
                 SDL_GetError());
    return false;
  }

  bool ok = false;
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  if (cmd != NULL) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src;
    SDL_GPUTextureTransferInfo dst;
    SDL_zero(src);
    SDL_zero(dst);
    src.texture = target->colour;
    src.w = (Uint32)target->width;
    src.h = (Uint32)target->height;
    src.d = 1;
    dst.transfer_buffer = transfer;
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);

    /* The bytes are in the transfer buffer only once the GPU has run the
     * copy, so wait for it. */
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence != NULL) {
      ok = SDL_WaitForGPUFences(gpu->device, true, &fence, 1);
      SDL_ReleaseGPUFence(gpu->device, fence);
    }
  }
  if (ok) {
    void *mapped = SDL_MapGPUTransferBuffer(gpu->device, transfer, false);
    ok = (mapped != NULL);
    if (ok) {
      SDL_memcpy(rgbaOut, mapped, size);
      SDL_UnmapGPUTransferBuffer(gpu->device, transfer);
    }
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: read pixels: %s",
                 SDL_GetError());
  }
  SDL_ReleaseGPUTransferBuffer(gpu->device, transfer);
  return ok;
}

/* Works out the matrix that looks along the light at the ground within
 * `radius` of `centre` and opens the pass that draws the shadow map. On any
 * failure the frame simply has no shadows. fu->lightDir is already unit
 * length. */
static void scene3dShadowBegin(Scene3dGpu *gpu, float strength,
                               const float centre[3], float radius) {
  Scene3dFragmentUniforms *fu = &gpu->fragmentUniforms;
  /* Far enough along the light to hold anything that can cast into the
   * area or be cast on inside it. */
  float reach = radius * 3.0f + 40.0f;
  const float *f = fu->lightDir;
  /* The map's x and y: square to the light and to each other. */
  float ux = 0.0f, uy = 1.0f, uz = 0.0f;
  if (SDL_fabsf(f[1]) > 0.98f) {
    uy = 0.0f;
    uz = -1.0f;
  }
  float rx = f[1] * uz - f[2] * uy;
  float ry = f[2] * ux - f[0] * uz;
  float rz = f[0] * uy - f[1] * ux;
  float rl = SDL_sqrtf(rx * rx + ry * ry + rz * rz);
  rx /= rl;
  ry /= rl;
  rz /= rl;
  ux = ry * f[2] - rz * f[1];
  uy = rz * f[0] - rx * f[2];
  uz = rx * f[1] - ry * f[0];

  /* The centre moves a whole map pixel at a time, so a shadow's edge does
   * not shimmer as the camera glides. */
  float texel = 2.0f * radius / (float)SCENE3D_SHADOW_MAP_SIZE;
  const float *c = centre;
  float cr = SDL_floorf((rx * c[0] + ry * c[1] + rz * c[2]) / texel) * texel;
  float cu = SDL_floorf((ux * c[0] + uy * c[1] + uz * c[2]) / texel) * texel;
  float cf = f[0] * c[0] + f[1] * c[1] + f[2] * c[2];

  float *m = fu->shadowViewProj;
  SDL_memset(m, 0, 16 * sizeof(float));
  m[0] = rx / radius;
  m[4] = ry / radius;
  m[8] = rz / radius;
  m[12] = -cr / radius;
  m[1] = ux / radius;
  m[5] = uy / radius;
  m[9] = uz / radius;
  m[13] = -cu / radius;
  m[2] = f[0] / (2.0f * reach);
  m[6] = f[1] / (2.0f * reach);
  m[10] = f[2] / (2.0f * reach);
  m[14] = 0.5f - cf / (2.0f * reach);
  m[15] = 1.0f;
  gpu->shadowRadius = radius;

  gpu->shadowCmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  if (gpu->shadowCmd == NULL) {
    return;
  }
  SDL_GPUDepthStencilTargetInfo depth;
  SDL_zero(depth);
  depth.texture = gpu->shadowMap;
  depth.clear_depth = 1.0f;
  depth.load_op = SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.cycle = true;
  gpu->shadowPass = SDL_BeginGPURenderPass(gpu->shadowCmd, NULL, 0, &depth);
  if (gpu->shadowPass == NULL) {
    SDL_CancelGPUCommandBuffer(gpu->shadowCmd);
    gpu->shadowCmd = NULL;
    return;
  }
  SDL_BindGPUGraphicsPipeline(gpu->shadowPass, gpu->shadowPipeline);

  /* The light's own pass uses the same shaders with the light's matrix and
   * everything but the alpha test turned off. */
  SDL_memcpy(gpu->shadowVertexUniforms.viewProj, m, 16 * sizeof(float));
  SDL_zero(gpu->shadowFragmentUniforms);

  fu->shadow[0] = strength > 1.0f ? 1.0f : strength;
  fu->shadow[1] = 1.0f / (float)SCENE3D_SHADOW_MAP_SIZE;
}

/* Where the middle of the picture meets the ground, for a frame that names no
 * shadow centre: along the eye's line to the level y = 0, or a fixed way along
 * it when that is far off or the eye looks at the sky. */
static void scene3dShadowCentre(const Scene3dGpuFrame *frame, float centre[3]) {
  const float reach = 40.0f;
  float inverse[16], farPoint[4], dir[3];
  const float *eye = frame->cameraPos;
  SDL_memcpy(centre, eye, 3 * sizeof(float));
  if (!scene3dMatInvert(inverse, frame->viewProj)) {
    return;
  }
  scene3dMatTransform(farPoint, inverse, 0.0f, 0.0f, 1.0f, 1.0f);
  if (SDL_fabsf(farPoint[3]) < 1e-12f) {
    return;
  }
  float len = 0.0f;
  for (int i = 0; i < 3; i++) {
    dir[i] = farPoint[i] / farPoint[3] - eye[i];
    len += dir[i] * dir[i];
  }
  len = SDL_sqrtf(len);
  if (len < 1e-6f) {
    return;
  }
  float along = reach * 0.5f;
  if (dir[1] / len < -1e-4f) {
    along = -eye[1] / (dir[1] / len);
    if (along > reach) {
      along = reach;
    }
  }
  for (int i = 0; i < 3; i++) {
    centre[i] = eye[i] + dir[i] / len * along;
  }
}

bool scene3dGpuFrameBegin(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                          const Scene3dGpuFrame *frame) {
  if (gpu == NULL || target == NULL || frame == NULL || gpu->cmd != NULL) {
    return false;
  }
  gpu->cmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  if (gpu->cmd == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: command buffer: %s",
                 SDL_GetError());
    return false;
  }

  SDL_GPUColorTargetInfo colour;
  SDL_zero(colour);
  colour.clear_color.r = frame->clearColour[0];
  colour.clear_color.g = frame->clearColour[1];
  colour.clear_color.b = frame->clearColour[2];
  colour.clear_color.a = frame->clearColour[3];
  colour.load_op = SDL_GPU_LOADOP_CLEAR;
  if (target->msaaColour != NULL) {
    colour.texture = target->msaaColour;
    colour.store_op = SDL_GPU_STOREOP_RESOLVE;
    colour.resolve_texture = target->colour;
    colour.cycle = true;
    colour.cycle_resolve_texture = true;
  } else {
    colour.texture = target->colour;
    colour.store_op = SDL_GPU_STOREOP_STORE;
    /* Cycling gives this frame fresh storage when the 2D renderer has not
     * finished with the last one. */
    colour.cycle = true;
  }

  SDL_GPUDepthStencilTargetInfo depth;
  SDL_zero(depth);
  depth.texture = target->depth;
  depth.clear_depth = 1.0f;
  depth.load_op = SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.cycle = true;

  gpu->pass = SDL_BeginGPURenderPass(gpu->cmd, &colour, 1, &depth);
  if (gpu->pass == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: render pass: %s",
                 SDL_GetError());
    SDL_CancelGPUCommandBuffer(gpu->cmd);
    gpu->cmd = NULL;
    return false;
  }
  gpu->boundPipeline = -1;
  gpu->keptCount = 0;
  SDL_zero(gpu->stats);
  SDL_memcpy(gpu->cameraPos, frame->cameraPos, sizeof gpu->cameraPos);

  /* The six sides of what the picture shows, from the rows of viewProj:
   * left, right, bottom, top, near and far. */
  {
    const float *m = frame->viewProj;
    for (int side = 0; side < 6; side++) {
      int row = side / 2;
      float sign = (side & 1) ? -1.0f : 1.0f;
      float *plane = gpu->planes[side];
      for (int k = 0; k < 4; k++) {
        float w = m[k * 4 + 3], v = m[k * 4 + row];
        /* Depth runs 0..1, so the near side is the depth row alone. */
        plane[k] = side == 4 ? v : w + sign * v;
      }
      float len = SDL_sqrtf(plane[0] * plane[0] + plane[1] * plane[1] +
                            plane[2] * plane[2]);
      if (len > 1e-12f) {
        for (int k = 0; k < 4; k++) {
          plane[k] /= len;
        }
      }
    }
  }

  SDL_memcpy(gpu->vertexUniforms.viewProj, frame->viewProj,
             sizeof gpu->vertexUniforms.viewProj);

  Scene3dFragmentUniforms *fu = &gpu->fragmentUniforms;
  SDL_zerop(fu);
  float lx = frame->lightDir[0], ly = frame->lightDir[1], lz = frame->lightDir[2];
  float len = SDL_sqrtf(lx * lx + ly * ly + lz * lz);
  if (len > 0.0f) {
    fu->lightDir[0] = lx / len;
    fu->lightDir[1] = ly / len;
    fu->lightDir[2] = lz / len;
  }
  for (int i = 0; i < 3; i++) {
    fu->lightColour[i] = frame->lightColour[i];
    fu->ambient[i] = frame->ambient[i];
    fu->fogColour[i] = frame->fogColour[i];
    fu->cameraPos[i] = frame->cameraPos[i];
  }
  fu->params[0] = frame->fogStart;
  fu->params[1] = frame->fogEnd;
  /* A frame that gives no time is drawn by this clock, kept under an hour so
   * the float holds a millisecond. */
  fu->shadow[2] = frame->time != 0.0f
                      ? frame->time
                      : (float)(SDL_GetTicks() % 3600000u) / 1000.0f;

  float strength = frame->shadowStrength;
  float radius = frame->shadowRadius;
  float centre[3];
  SDL_memcpy(centre, frame->shadowCentre, sizeof centre);
  if (strength <= 0.0f && radius <= 0.0f) {
    strength = SCENE3D_SHADOW_STRENGTH;
    scene3dShadowCentre(frame, centre);
  }
  if (radius <= 0.0f) {
    radius = SCENE3D_SHADOW_RADIUS;
  }
  if (!(frame->flags & SCENE3D_FRAME_NO_SHADOWS) && strength > 0.0f &&
      gpu->shadowMap != NULL && len > 0.0f) {
    scene3dShadowBegin(gpu, strength, centre, radius);
  }
  return true;
}

/* Draws `count` indices of a draw's mesh from `first` into the frame, through
 * the pipeline its flags pick, with `blend` added to them. */
static void scene3dDrawRange(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                             uint32_t blend, Uint32 first, Uint32 count,
                             SDL_GPUTextureSamplerBinding samplers[2],
                             SDL_GPUBufferBinding *vertexBinding,
                             SDL_GPUBufferBinding *indexBinding) {
  int pipeline =
      (int)((draw->flags | blend) & (SCENE3D_PIPELINE_COUNT - 1));
  if (pipeline != gpu->boundPipeline) {
    SDL_BindGPUGraphicsPipeline(gpu->pass, gpu->pipelines[pipeline]);
    gpu->boundPipeline = pipeline;
  }

  SDL_memcpy(gpu->vertexUniforms.model, draw->model,
             sizeof gpu->vertexUniforms.model);
  gpu->fragmentUniforms.params[2] = draw->alphaCutoff;
  gpu->fragmentUniforms.params[3] = draw->haze;
  SDL_PushGPUVertexUniformData(gpu->cmd, 0, &gpu->vertexUniforms,
                               sizeof gpu->vertexUniforms);
  SDL_PushGPUFragmentUniformData(gpu->cmd, 0, &gpu->fragmentUniforms,
                                 sizeof gpu->fragmentUniforms);

  /* The draw's texture, then the shadow map (plain white, which reads as
   * nothing in the way, in a frame without shadows). */
  SDL_memset(samplers, 0, 2 * sizeof samplers[0]);
  if (draw->texture != NULL) {
    samplers[0].texture = draw->texture->texture;
    samplers[0].sampler = draw->texture->sampler;
  } else {
    samplers[0].texture = gpu->white;
    samplers[0].sampler = gpu->samplerNearest;
  }
  samplers[1].texture = gpu->shadowPass != NULL ? gpu->shadowMap : gpu->white;
  samplers[1].sampler = gpu->samplerNearest;
  SDL_BindGPUFragmentSamplers(gpu->pass, 0, samplers, 2);

  SDL_zerop(vertexBinding);
  SDL_zerop(indexBinding);
  vertexBinding->buffer = draw->mesh->vertexBuffer;
  indexBinding->buffer = draw->mesh->indexBuffer;
  SDL_BindGPUVertexBuffers(gpu->pass, 0, vertexBinding, 1);
  SDL_BindGPUIndexBuffer(gpu->pass, indexBinding,
                         SDL_GPU_INDEXELEMENTSIZE_32BIT);
  SDL_DrawGPUIndexedPrimitives(gpu->pass, count, 1, first, 0, 0);
  gpu->stats.draws++;
  gpu->stats.triangles += count / 3;
}

/* Keeps part of a draw for the end of the frame. */
static void scene3dKeep(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                        Uint32 first, Uint32 count, float rank) {
  if (gpu->keptCount == gpu->keptCap) {
    int cap = gpu->keptCap > 0 ? gpu->keptCap * 2 : 64;
    Scene3dKept *grown = SDL_realloc(gpu->kept, (size_t)cap * sizeof *grown);
    if (grown == NULL) {
      return;
    }
    gpu->kept = grown;
    gpu->keptCap = cap;
  }
  Scene3dKept *k = &gpu->kept[gpu->keptCount++];
  k->draw = *draw;
  k->first = first;
  k->count = count;
  k->rank = rank;
}

/* Ranks that put the ground's water first and a caller's own blended draws
 * last, with the see-through parts of models between them by distance. */
#define SCENE3D_RANK_GROUND 1.0e30f
#define SCENE3D_RANK_ASKED  (-1.0f)

void scene3dGpuFrameDraw(Scene3dGpu *gpu, const Scene3dGpuDraw *draw) {
  if (gpu == NULL || gpu->pass == NULL || draw == NULL ||
      draw->mesh == NULL || draw->mesh->indexCount == 0) {
    return;
  }
  const Scene3dGpuMesh *mesh = draw->mesh;

  /* The ball round the mesh, where the draw puts it. A mesh wholly outside
   * the picture is not drawn, and one wholly outside the shadow map's
   * ground casts nothing that could be seen. */
  const float *mm = draw->model;
  float centre[3];
  for (int k = 0; k < 3; k++) {
    centre[k] = mm[k] * mesh->centre[0] + mm[4 + k] * mesh->centre[1] +
                mm[8 + k] * mesh->centre[2] + mm[12 + k];
  }
  float grow = 0.0f;
  for (int col = 0; col < 3; col++) {
    float len = SDL_sqrtf(mm[col * 4] * mm[col * 4] +
                          mm[col * 4 + 1] * mm[col * 4 + 1] +
                          mm[col * 4 + 2] * mm[col * 4 + 2]);
    if (len > grow) grow = len;
  }
  float radius = mesh->radius * grow;
  bool inView = true;
  for (int side = 0; side < 6 && inView; side++) {
    const float *plane = gpu->planes[side];
    inView = plane[0] * centre[0] + plane[1] * centre[1] +
             plane[2] * centre[2] + plane[3] >= -radius;
  }
  bool casts = gpu->shadowPass != NULL &&
               (draw->flags & SCENE3D_DRAW_NO_SHADOW) == 0 &&
               mesh->solidCount > 0;
  if (casts) {
    const float *sm = gpu->fragmentUniforms.shadowViewProj;
    float reach = 1.0f + radius / gpu->shadowRadius;
    float sx = sm[0] * centre[0] + sm[4] * centre[1] + sm[8] * centre[2] + sm[12];
    float sy = sm[1] * centre[0] + sm[5] * centre[1] + sm[9] * centre[2] + sm[13];
    casts = SDL_fabsf(sx) <= reach && SDL_fabsf(sy) <= reach;
  }
  if (!inView && !casts) {
    gpu->stats.leftOut++;
    return;
  }

  if (draw->flags & SCENE3D_DRAW_BLEND) {
    /* Later ones get a lower rank, so they keep the order they came in. */
    scene3dKeep(gpu, draw, 0, mesh->indexCount,
                SCENE3D_RANK_ASKED - (float)gpu->keptCount);
    return;
  }
  if (inView && mesh->indexCount > mesh->solidCount) {
    /* A mesh that is not moved is ground, already in world space. */
    const float *m = draw->model;
    float rank = SCENE3D_RANK_GROUND;
    if (m[12] != 0.0f || m[13] != 0.0f || m[14] != 0.0f) {
      float dx = m[12] - gpu->cameraPos[0], dy = m[13] - gpu->cameraPos[1];
      float dz = m[14] - gpu->cameraPos[2];
      rank = dx * dx + dy * dy + dz * dz;
    }
    scene3dKeep(gpu, draw, mesh->solidCount,
                mesh->indexCount - mesh->solidCount, rank);
  }
  if (mesh->solidCount == 0) {
    return;
  }

  SDL_GPUTextureSamplerBinding samplers[2];
  SDL_GPUBufferBinding vertexBinding, indexBinding;
  if (inView) {
    scene3dDrawRange(gpu, draw, 0, 0, mesh->solidCount, samplers,
                     &vertexBinding, &indexBinding);
  } else {
    SDL_memset(samplers, 0, sizeof samplers);
    samplers[0].texture =
        draw->texture != NULL ? draw->texture->texture : gpu->white;
    samplers[0].sampler =
        draw->texture != NULL ? draw->texture->sampler : gpu->samplerNearest;
    samplers[1].sampler = gpu->samplerNearest;
    SDL_zero(vertexBinding);
    SDL_zero(indexBinding);
    vertexBinding.buffer = mesh->vertexBuffer;
    indexBinding.buffer = mesh->indexBuffer;
  }

  if (!casts) {
    return;
  }
  /* The same mesh as the light sees it. */
  SDL_memcpy(gpu->shadowVertexUniforms.model, draw->model,
             sizeof gpu->shadowVertexUniforms.model);
  gpu->shadowFragmentUniforms.params[2] = draw->alphaCutoff;
  SDL_PushGPUVertexUniformData(gpu->shadowCmd, 0, &gpu->shadowVertexUniforms,
                               sizeof gpu->shadowVertexUniforms);
  SDL_PushGPUFragmentUniformData(gpu->shadowCmd, 0,
                                 &gpu->shadowFragmentUniforms,
                                 sizeof gpu->shadowFragmentUniforms);
  samplers[1].texture = gpu->white;
  SDL_BindGPUFragmentSamplers(gpu->shadowPass, 0, samplers, 2);
  SDL_BindGPUVertexBuffers(gpu->shadowPass, 0, &vertexBinding, 1);
  SDL_BindGPUIndexBuffer(gpu->shadowPass, &indexBinding,
                         SDL_GPU_INDEXELEMENTSIZE_32BIT);
  SDL_DrawGPUIndexedPrimitives(gpu->shadowPass, mesh->solidCount, 1, 0, 0, 0);
  gpu->stats.shadowDraws++;
  gpu->stats.shadowTriangles += mesh->solidCount / 3;
}

static int scene3dKeptCompare(const void *a, const void *b) {
  float ra = ((const Scene3dKept *)a)->rank, rb = ((const Scene3dKept *)b)->rank;
  return ra > rb ? -1 : ra < rb ? 1 : 0;
}

bool scene3dGpuFrameEnd(Scene3dGpu *gpu) {
  if (gpu == NULL || gpu->cmd == NULL) {
    return false;
  }
  /* Everything see-through, over the finished solid picture. */
  if (gpu->keptCount > 1) {
    SDL_qsort(gpu->kept, (size_t)gpu->keptCount, sizeof *gpu->kept,
              scene3dKeptCompare);
  }
  for (int i = 0; i < gpu->keptCount; i++) {
    const Scene3dKept *k = &gpu->kept[i];
    SDL_GPUTextureSamplerBinding samplers[2];
    SDL_GPUBufferBinding vertexBinding, indexBinding;
    scene3dDrawRange(gpu, &k->draw, SCENE3D_DRAW_BLEND, k->first, k->count,
                     samplers, &vertexBinding, &indexBinding);
  }
  gpu->stats.blendedDraws = gpu->keptCount;
  gpu->keptCount = 0;

  /* The shadow map goes to the GPU first: the frame reads it. */
  if (gpu->shadowCmd != NULL) {
    SDL_EndGPURenderPass(gpu->shadowPass);
    gpu->shadowPass = NULL;
    if (!SDL_SubmitGPUCommandBuffer(gpu->shadowCmd)) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: submit shadows: %s",
                   SDL_GetError());
    }
    gpu->shadowCmd = NULL;
  }
  SDL_EndGPURenderPass(gpu->pass);
  gpu->pass = NULL;
  bool ok = SDL_SubmitGPUCommandBuffer(gpu->cmd);
  gpu->cmd = NULL;
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: submit: %s",
                 SDL_GetError());
  }
  return ok;
}

void scene3dGpuFrameStats(const Scene3dGpu *gpu, Scene3dGpuStats *out) {
  if (out == NULL) {
    return;
  }
  if (gpu == NULL) {
    SDL_zerop(out);
    return;
  }
  *out = gpu->stats;
}
