/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          gputest
 * Filename:      gputest.c
 * Purpose:
 *   The test scenes (gputest.h). Only SDL's GPU API is used,
 *   so the same code draws natively through SDL's own
 *   drivers and on the web through src/wasm/sdl_gpu_web.c.
 *   Shaders: the .hlsl files in shaders/, built by
 *   build_test_shaders.py
 *   into gputest_shaders.inc (SPIR-V natively, WGSL on the
 *   web).
 *********************************************************/

#include "gputest.h"

#include <SDL3/SDL.h>

#include "gputest_shaders.inc"

#define ARRAY_SIZE 64
#define ARRAY_LAYERS 3
#define ARRAY_LEVELS 7
#define FETCH_WIDTH 64
#define SHADOW_SIZE 256
#define GRID 20 /* the uniforms scene draws GRID x GRID cubes */

typedef struct Vertex {
  float pos[3];
  float uv[2];
  Uint8 colour[4];
} Vertex;

typedef struct VertexUniforms {
  float mvp[16];
  float light[16];
  float offset[4];
  float scale[4];
} VertexUniforms;

typedef struct FragmentUniforms {
  float tint[4];
  float mode[4];
} FragmentUniforms;

typedef struct Mesh {
  SDL_GPUBuffer *vertices;
  SDL_GPUBuffer *indices;
  Uint32 count;
} Mesh;

enum { MESH_CUBE, MESH_GROUND, MESH_QUAD, MESH_RIBBON, MESH_COUNT };
enum { SAMP_NEAREST, SAMP_LINEAR, SAMP_MIPS, SAMP_REPEAT, SAMP_COUNT };
enum {
  PIPE_MESH,
  PIPE_MESH_FRONT,
  PIPE_MESH_NONE,
  PIPE_BLEND,
  PIPE_SHADOW,
  PIPE_HDR,
  PIPE_TWO,
  PIPE_POST,
  PIPE_POST16,
  PIPE_COUNT
};

struct GpuTest {
  SDL_GPUDevice *device;
  SDL_GPUShader *vert, *frag, *fragTwo, *shadowFrag, *screenVert, *postFrag;
  SDL_GPUGraphicsPipeline *pipes[PIPE_COUNT];
  Mesh meshes[MESH_COUNT];
  SDL_GPUSampler *samplers[SAMP_COUNT];
  SDL_GPUTexture *array, *white, *fetch;
  SDL_GPUTexture *out, *depth;
  SDL_GPUTexture *shadow;
  SDL_GPUTexture *hdrMsaa, *hdrDepth, *hdr;
  SDL_GPUTexture *second;     /* R32F */
  SDL_GPUTexture *copyA, *copyB;
  SDL_GPUTexture *sized, *sizedDepth;
  Uint32 sizedW, sizedH;
  SDL_GPUTransferBuffer *download;
  Uint8 *pixels;
  int draws;
};

static const char *const kScenes[] = {
    "clear", "mesh",    "uniforms", "textures", "blend",   "cull",   "shadow",
    "msaa",  "targets", "fetch",    "copy",     "resize",  "draws2000",
};

int gpuTestSceneCount(void) { return (int)SDL_arraysize(kScenes); }

const char *gpuTestSceneName(int scene) {
  return scene >= 0 && scene < gpuTestSceneCount() ? kScenes[scene] : NULL;
}

int gpuTestSceneFind(const char *name) {
  for (int i = 0; i < gpuTestSceneCount(); i++) {
    if (SDL_strcmp(kScenes[i], name) == 0) return i;
  }
  return -1;
}

/* ---- Matrices (column-major, depth 0..1, right-handed) ---- */

static void matIdentity(float *m) {
  SDL_memset(m, 0, 16 * sizeof(float));
  m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void matMul(float *out, const float *a, const float *b) {
  float r[16];
  for (int c = 0; c < 4; c++) {
    for (int row = 0; row < 4; row++) {
      float s = 0.0f;
      for (int k = 0; k < 4; k++) s += a[k * 4 + row] * b[c * 4 + k];
      r[c * 4 + row] = s;
    }
  }
  SDL_memcpy(out, r, sizeof r);
}

static void matPerspective(float *m, float fovy, float aspect, float n, float f) {
  float t = 1.0f / SDL_tanf(fovy * 0.5f);
  SDL_memset(m, 0, 16 * sizeof(float));
  m[0] = t / aspect;
  m[5] = t;
  m[10] = f / (n - f);
  m[11] = -1.0f;
  m[14] = n * f / (n - f);
}

static void matOrtho(float *m, float half, float n, float f) {
  matIdentity(m);
  m[0] = 1.0f / half;
  m[5] = 1.0f / half;
  m[10] = 1.0f / (n - f);
  m[14] = n / (n - f);
}

static void matLookAt(float *m, const float *eye, const float *at) {
  float f[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
  float l = SDL_sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
  for (int i = 0; i < 3; i++) f[i] /= l;
  float up[3] = {0.0f, 1.0f, 0.0f};
  float s[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2],
                f[0] * up[1] - f[1] * up[0]};
  l = SDL_sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
  for (int i = 0; i < 3; i++) s[i] /= l;
  float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2],
                s[0] * f[1] - s[1] * f[0]};
  matIdentity(m);
  m[0] = s[0];
  m[4] = s[1];
  m[8] = s[2];
  m[1] = u[0];
  m[5] = u[1];
  m[9] = u[2];
  m[2] = -f[0];
  m[6] = -f[1];
  m[10] = -f[2];
  m[12] = -(s[0] * eye[0] + s[1] * eye[1] + s[2] * eye[2]);
  m[13] = -(u[0] * eye[0] + u[1] * eye[1] + u[2] * eye[2]);
  m[14] = f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2];
}

static void matRotateY(float *m, float a) {
  matIdentity(m);
  m[0] = SDL_cosf(a);
  m[8] = SDL_sinf(a);
  m[2] = -SDL_sinf(a);
  m[10] = SDL_cosf(a);
}

static void matRotateX(float *m, float a) {
  matIdentity(m);
  m[5] = SDL_cosf(a);
  m[9] = -SDL_sinf(a);
  m[6] = SDL_sinf(a);
  m[10] = SDL_cosf(a);
}

/* ---- Making things ---- */

static SDL_GPUShader *makeShader(SDL_GPUDevice *d, const void *spirv, size_t spirvSize,
                                 const char *wgsl, SDL_GPUShaderStage stage,
                                 Uint32 samplers, Uint32 uniforms) {
  SDL_GPUShaderCreateInfo info;
  SDL_zero(info);
#ifdef __EMSCRIPTEN__
  (void)spirv;
  (void)spirvSize;
  info.code = (const Uint8 *)wgsl;
  info.code_size = SDL_strlen(wgsl);
  info.format = SDL_GPU_SHADERFORMAT_WGSL;
#else
  (void)wgsl;
  info.code = spirv;
  info.code_size = spirvSize;
  info.format = SDL_GPU_SHADERFORMAT_SPIRV;
#endif
  info.entrypoint = "main";
  info.stage = stage;
  info.num_samplers = samplers;
  info.num_uniform_buffers = uniforms;
  return SDL_CreateGPUShader(d, &info);
}

#ifdef __EMSCRIPTEN__
#define SHADER(d, name, stage, samplers, uniforms) \
  makeShader(d, NULL, 0, name##Wgsl, stage, samplers, uniforms)
#else
#define SHADER(d, name, stage, samplers, uniforms) \
  makeShader(d, name##Spirv, sizeof name##Spirv, NULL, stage, samplers, uniforms)
#endif

typedef struct PipeDesc {
  SDL_GPUShader *vert, *frag;
  SDL_GPUCullMode cull;
  bool blend;
  bool depth;      /* has a depth target */
  bool depthWrite;
  bool bias;
  bool meshInput;  /* the Vertex layout; false: no vertex buffer */
  int colourTargets;
  SDL_GPUTextureFormat formats[2];
  SDL_GPUSampleCount samples;
} PipeDesc;

static float s_biasVariant;

static SDL_GPUGraphicsPipeline *makePipeline(SDL_GPUDevice *d, const PipeDesc *p) {
  SDL_GPUGraphicsPipelineCreateInfo info;
  SDL_zero(info);
  SDL_GPUVertexBufferDescription vb;
  SDL_zero(vb);
  SDL_GPUVertexAttribute attrs[3];
  SDL_zero(attrs);
  info.vertex_shader = p->vert;
  info.fragment_shader = p->frag;
  if (p->meshInput) {
    vb.slot = 0;
    vb.pitch = sizeof(Vertex);
    vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    attrs[0].location = 0;
    attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    attrs[0].offset = 0;
    attrs[1].location = 1;
    attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attrs[1].offset = 12;
    attrs[2].location = 2;
    attrs[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    attrs[2].offset = 20;
    info.vertex_input_state.vertex_buffer_descriptions = &vb;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attrs;
    info.vertex_input_state.num_vertex_attributes = 3;
  }
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = p->cull;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.rasterizer_state.enable_depth_clip = true;
  if (p->bias) {
    info.rasterizer_state.enable_depth_bias = true;
    info.rasterizer_state.depth_bias_constant_factor = 1.5f;
    info.rasterizer_state.depth_bias_slope_factor = 2.0f + s_biasVariant * 0.01f;
  }
  info.multisample_state.sample_count = p->samples;
  SDL_GPUColorTargetDescription targets[2];
  SDL_zero(targets);
  for (int i = 0; i < p->colourTargets; i++) {
    targets[i].format = p->formats[i];
    if (p->blend) {
      SDL_GPUColorTargetBlendState *b = &targets[i].blend_state;
      b->enable_blend = true;
      b->src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
      b->dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
      b->color_blend_op = SDL_GPU_BLENDOP_ADD;
      b->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
      b->dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
      b->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    }
  }
  info.target_info.color_target_descriptions = targets;
  info.target_info.num_color_targets = (Uint32)p->colourTargets;
  if (p->depth) {
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = p->depthWrite;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
  }
  return SDL_CreateGPUGraphicsPipeline(d, &info);
}

static SDL_GPUTexture *makeTexture(SDL_GPUDevice *d, SDL_GPUTextureType type,
                                   SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                                   Uint32 w, Uint32 h, Uint32 layers, Uint32 levels,
                                   SDL_GPUSampleCount samples) {
  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = type;
  info.format = format;
  info.usage = usage;
  info.width = w;
  info.height = h;
  info.layer_count_or_depth = layers;
  info.num_levels = levels;
  info.sample_count = samples;
  return SDL_CreateGPUTexture(d, &info);
}

static SDL_GPUSampler *makeSampler(SDL_GPUDevice *d, SDL_GPUFilter filter,
                                   SDL_GPUSamplerMipmapMode mips, SDL_GPUSamplerAddressMode addr,
                                   float maxLod) {
  SDL_GPUSamplerCreateInfo info;
  SDL_zero(info);
  info.min_filter = info.mag_filter = filter;
  info.mipmap_mode = mips;
  info.address_mode_u = info.address_mode_v = info.address_mode_w = addr;
  info.max_lod = maxLod;
  return SDL_CreateGPUSampler(d, &info);
}

/* An upload of size bytes; fill writes them. Each upload maps the one
   transfer buffer again, cycling on all but the first. */
typedef struct Uploader {
  SDL_GPUDevice *device;
  SDL_GPUCopyPass *pass;
  SDL_GPUTransferBuffer *transfer;
  Uint32 size;
  bool mapped;
} Uploader;

static Uint8 *uploadMap(Uploader *u, Uint32 size) {
  if (size > u->size) return NULL;
  Uint8 *p = SDL_MapGPUTransferBuffer(u->device, u->transfer, u->mapped);
  u->mapped = true;
  return p;
}

static void uploadBuffer(Uploader *u, SDL_GPUBuffer *buffer, const void *data, Uint32 size) {
  Uint8 *p = uploadMap(u, size);
  if (p == NULL) return;
  SDL_memcpy(p, data, size);
  SDL_UnmapGPUTransferBuffer(u->device, u->transfer);
  SDL_GPUTransferBufferLocation from = {u->transfer, 0};
  SDL_GPUBufferRegion to = {buffer, 0, size};
  SDL_UploadToGPUBuffer(u->pass, &from, &to, false);
}

static Mesh makeMesh(Uploader *u, const Vertex *v, Uint32 nv, const Uint32 *idx, Uint32 ni) {
  Mesh m;
  SDL_GPUBufferCreateInfo info;
  SDL_zero(info);
  info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
  info.size = nv * (Uint32)sizeof(Vertex);
  m.vertices = SDL_CreateGPUBuffer(u->device, &info);
  info.usage = SDL_GPU_BUFFERUSAGE_INDEX;
  info.size = ni * 4;
  m.indices = SDL_CreateGPUBuffer(u->device, &info);
  m.count = ni;
  if (m.vertices) uploadBuffer(u, m.vertices, v, nv * (Uint32)sizeof(Vertex));
  if (m.indices) uploadBuffer(u, m.indices, idx, ni * 4);
  return m;
}

static Vertex vtx(float x, float y, float z, float s, float t, Uint8 r, Uint8 g, Uint8 b,
                  Uint8 a) {
  Vertex v = {{x, y, z}, {s, t}, {r, g, b, a}};
  return v;
}

static void makeMeshes(GpuTest *t, Uploader *u) {
  /* A unit cube, each face its own colour, counter-clockwise outside. */
  static const float faces[6][4][3] = {
      {{1, -1, 1}, {1, -1, -1}, {1, 1, -1}, {1, 1, 1}},
      {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}},
      {{-1, 1, 1}, {1, 1, 1}, {1, 1, -1}, {-1, 1, -1}},
      {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}},
      {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},
      {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}},
  };
  static const Uint8 colours[6][3] = {{230, 80, 60},  {60, 200, 90},  {240, 220, 80},
                                      {90, 90, 220},  {220, 120, 220}, {80, 210, 220}};
  Vertex v[64];
  Uint32 idx[256];
  for (int f = 0; f < 6; f++) {
    for (int k = 0; k < 4; k++) {
      v[f * 4 + k] = vtx(faces[f][k][0], faces[f][k][1], faces[f][k][2],
                         (k == 1 || k == 2) ? 1.0f : 0.0f, (k >= 2) ? 0.0f : 1.0f,
                         colours[f][0], colours[f][1], colours[f][2], 255);
    }
    Uint32 b = (Uint32)f * 4;
    Uint32 *i = &idx[f * 6];
    i[0] = b;
    i[1] = b + 1;
    i[2] = b + 2;
    i[3] = b;
    i[4] = b + 2;
    i[5] = b + 3;
  }
  t->meshes[MESH_CUBE] = makeMesh(u, v, 24, idx, 36);

  v[0] = vtx(-4, -1, 4, 0, 4, 200, 200, 190, 255);
  v[1] = vtx(4, -1, 4, 4, 4, 200, 200, 190, 255);
  v[2] = vtx(4, -1, -4, 4, 0, 200, 200, 190, 255);
  v[3] = vtx(-4, -1, -4, 0, 0, 200, 200, 190, 255);
  Uint32 quad[6] = {0, 1, 2, 0, 2, 3};
  t->meshes[MESH_GROUND] = makeMesh(u, v, 4, quad, 6);

  v[0] = vtx(-1, -1, 0, 0, 1, 255, 255, 255, 255);
  v[1] = vtx(1, -1, 0, 1, 1, 255, 255, 255, 255);
  v[2] = vtx(1, 1, 0, 1, 0, 255, 255, 255, 255);
  v[3] = vtx(-1, 1, 0, 0, 0, 255, 255, 255, 255);
  t->meshes[MESH_QUAD] = makeMesh(u, v, 4, quad, 6);

  /* A ribbon of 32 columns: vertex i (bottom) and 32 + i (top). */
  for (int i = 0; i < 32; i++) {
    float x = -3.0f + 6.0f * (float)i / 31.0f;
    v[i] = vtx(x, -0.5f, 0, 0, 0, 255, 255, 255, 255);
    v[32 + i] = vtx(x, 0.5f, 0, 0, 0, 120, 120, 120, 255);
  }
  int n = 0;
  for (Uint32 i = 0; i < 31; i++) {
    idx[n++] = i;
    idx[n++] = i + 1;
    idx[n++] = 33 + i;
    idx[n++] = i;
    idx[n++] = 33 + i;
    idx[n++] = 32 + i;
  }
  t->meshes[MESH_RIBBON] = makeMesh(u, v, 64, idx, (Uint32)n);
}

static void makeTextures(GpuTest *t, Uploader *u) {
  SDL_GPUDevice *d = t->device;
  t->array = makeTexture(d, SDL_GPU_TEXTURETYPE_2D_ARRAY, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                         SDL_GPU_TEXTUREUSAGE_SAMPLER, ARRAY_SIZE, ARRAY_SIZE, ARRAY_LAYERS,
                         ARRAY_LEVELS, SDL_GPU_SAMPLECOUNT_1);
  /* Every level of every layer in one upload buffer, one region each. */
  static const Uint8 layerColour[ARRAY_LAYERS][3] = {{255, 90, 70}, {80, 220, 100}, {90, 140, 255}};
  static const Uint8 levelColour[ARRAY_LEVELS][3] = {{255, 255, 255}, {255, 230, 0}, {0, 230, 230},
                                                     {230, 0, 230},   {255, 128, 0}, {0, 0, 0},
                                                     {128, 128, 128}};
  Uint32 total = 0;
  for (int l = 0; l < ARRAY_LEVELS; l++) {
    Uint32 s = ARRAY_SIZE >> l;
    total += s * s * 4 * ARRAY_LAYERS;
  }
  Uint8 *p = uploadMap(u, total);
  Uint32 offsets[ARRAY_LAYERS][ARRAY_LEVELS];
  Uint32 at = 0;
  for (int layer = 0; layer < ARRAY_LAYERS && p; layer++) {
    for (int l = 0; l < ARRAY_LEVELS; l++) {
      Uint32 s = ARRAY_SIZE >> l;
      Uint32 square = SDL_max(1u, 8u >> l);
      offsets[layer][l] = at;
      for (Uint32 y = 0; y < s; y++) {
        for (Uint32 x = 0; x < s; x++) {
          Uint8 *px = p + at + (y * s + x) * 4;
          bool odd = ((x / square) + (y / square)) & 1;
          const Uint8 *c = odd ? layerColour[layer] : levelColour[l];
          px[0] = c[0];
          px[1] = c[1];
          px[2] = c[2];
          px[3] = 255;
        }
      }
      at += s * s * 4;
    }
  }
  if (p) {
    SDL_UnmapGPUTransferBuffer(d, u->transfer);
    for (int layer = 0; layer < ARRAY_LAYERS; layer++) {
      for (int l = 0; l < ARRAY_LEVELS; l++) {
        SDL_GPUTextureTransferInfo from;
        SDL_zero(from);
        from.transfer_buffer = u->transfer;
        from.offset = offsets[layer][l];
        SDL_GPUTextureRegion to;
        SDL_zero(to);
        to.texture = t->array;
        to.mip_level = (Uint32)l;
        to.layer = (Uint32)layer;
        to.w = to.h = ARRAY_SIZE >> l;
        to.d = 1;
        SDL_UploadToGPUTexture(u->pass, &from, &to, false);
      }
    }
  }

  t->white = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                         SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1, 1, 1, SDL_GPU_SAMPLECOUNT_1);
  p = uploadMap(u, 4);
  if (p) {
    p[0] = p[1] = p[2] = p[3] = 255;
    SDL_UnmapGPUTransferBuffer(d, u->transfer);
    SDL_GPUTextureTransferInfo from = {u->transfer, 0, 0, 0};
    SDL_GPUTextureRegion to;
    SDL_zero(to);
    to.texture = t->white;
    to.w = to.h = to.d = 1;
    SDL_UploadToGPUTexture(u->pass, &from, &to, false);
  }

  t->fetch = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,
                         SDL_GPU_TEXTUREUSAGE_SAMPLER, FETCH_WIDTH, 1, 1, 1,
                         SDL_GPU_SAMPLECOUNT_1);
  p = uploadMap(u, FETCH_WIDTH * 16);
  if (p) {
    float *f = (float *)p;
    for (int i = 0; i < FETCH_WIDTH; i++) {
      float a = (float)(i % 32) * 0.4f + (i >= 32 ? 0.8f : 0.0f);
      f[i * 4 + 0] = 0.6f * SDL_sinf(a);
      f[i * 4 + 1] = 0.5f + 0.5f * SDL_sinf(a);
      f[i * 4 + 2] = 0.5f + 0.5f * SDL_sinf(a + 2.1f);
      f[i * 4 + 3] = 0.5f + 0.5f * SDL_sinf(a + 4.2f);
    }
    SDL_UnmapGPUTransferBuffer(d, u->transfer);
    SDL_GPUTextureTransferInfo from = {u->transfer, 0, 0, 0};
    SDL_GPUTextureRegion to;
    SDL_zero(to);
    to.texture = t->fetch;
    to.w = FETCH_WIDTH;
    to.h = to.d = 1;
    SDL_UploadToGPUTexture(u->pass, &from, &to, false);
  }
}

GpuTest *gpuTestCreate(SDL_GPUDevice *d, SDL_GPUCommandBuffer *cmd) {
  GpuTest *t = SDL_calloc(1, sizeof *t);
  if (t == NULL) return NULL;
  t->device = d;
  t->vert = SHADER(d, kGpuTestVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 1);
  t->frag = SHADER(d, kGpuTestFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 2);
  t->fragTwo = SHADER(d, kGpuTestFragTwo, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 2);
  t->shadowFrag = SHADER(d, kGpuTestShadowFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
  t->screenVert = SHADER(d, kGpuTestScreenVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
  t->postFrag = SHADER(d, kGpuTestPostFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
  if (!t->vert || !t->frag || !t->fragTwo || !t->shadowFrag || !t->screenVert ||
      !t->postFrag) {
    gpuTestDestroy(t);
    return NULL;
  }
  const SDL_GPUTextureFormat rgba8 = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  PipeDesc p;
  SDL_zero(p);
  p.vert = t->vert;
  p.frag = t->frag;
  p.cull = SDL_GPU_CULLMODE_BACK;
  p.depth = p.depthWrite = p.meshInput = true;
  p.colourTargets = 1;
  p.formats[0] = rgba8;
  p.samples = SDL_GPU_SAMPLECOUNT_1;
  t->pipes[PIPE_MESH] = makePipeline(d, &p);
  p.cull = SDL_GPU_CULLMODE_FRONT;
  t->pipes[PIPE_MESH_FRONT] = makePipeline(d, &p);
  p.cull = SDL_GPU_CULLMODE_NONE;
  t->pipes[PIPE_MESH_NONE] = makePipeline(d, &p);
  p.blend = true;
  p.depthWrite = false;
  t->pipes[PIPE_BLEND] = makePipeline(d, &p);
  p.blend = false;
  p.depthWrite = true;
  p.cull = SDL_GPU_CULLMODE_BACK;
  p.formats[0] = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
  p.samples = SDL_GPU_SAMPLECOUNT_4;
  t->pipes[PIPE_HDR] = makePipeline(d, &p);
  p.samples = SDL_GPU_SAMPLECOUNT_1;
  p.frag = t->fragTwo;
  p.colourTargets = 2;
  p.formats[0] = rgba8;
  p.formats[1] = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
  t->pipes[PIPE_TWO] = makePipeline(d, &p);
  p.frag = t->shadowFrag;
  p.colourTargets = 0;
  p.bias = true;
  t->pipes[PIPE_SHADOW] = makePipeline(d, &p);
  SDL_zero(p);
  p.vert = t->screenVert;
  p.frag = t->postFrag;
  p.cull = SDL_GPU_CULLMODE_NONE;
  p.colourTargets = 1;
  p.formats[0] = rgba8;
  p.samples = SDL_GPU_SAMPLECOUNT_1;
  t->pipes[PIPE_POST] = makePipeline(d, &p);
  t->pipes[PIPE_POST16] = NULL;
  for (int i = 0; i < PIPE_COUNT; i++) {
    if (i != PIPE_POST16 && t->pipes[i] == NULL) {
      gpuTestDestroy(t);
      return NULL;
    }
  }

  t->samplers[SAMP_NEAREST] = makeSampler(d, SDL_GPU_FILTER_NEAREST, SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
                                          SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, 0.0f);
  t->samplers[SAMP_LINEAR] = makeSampler(d, SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
                                         SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, 0.0f);
  t->samplers[SAMP_MIPS] = makeSampler(d, SDL_GPU_FILTER_NEAREST, SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
                                       SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, 16.0f);
  t->samplers[SAMP_REPEAT] = makeSampler(d, SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
                                         SDL_GPU_SAMPLERADDRESSMODE_REPEAT, 16.0f);

  const SDL_GPUTextureUsageFlags target =
      SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  t->out = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, rgba8, target, GPUTEST_WIDTH, GPUTEST_HEIGHT,
                       1, 1, SDL_GPU_SAMPLECOUNT_1);
  t->depth = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                         SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, GPUTEST_WIDTH,
                         GPUTEST_HEIGHT, 1, 1, SDL_GPU_SAMPLECOUNT_1);
  t->shadow = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                          SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                          SHADOW_SIZE, SHADOW_SIZE, 1, 1, SDL_GPU_SAMPLECOUNT_1);
  t->hdrMsaa = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                           SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, GPUTEST_WIDTH, GPUTEST_HEIGHT, 1, 1,
                           SDL_GPU_SAMPLECOUNT_4);
  t->hdrDepth = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                            SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, GPUTEST_WIDTH,
                            GPUTEST_HEIGHT, 1, 1, SDL_GPU_SAMPLECOUNT_4);
  t->hdr = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, target,
                       GPUTEST_WIDTH, GPUTEST_HEIGHT, 1, 1, SDL_GPU_SAMPLECOUNT_1);
  t->second = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, target,
                          GPUTEST_WIDTH, GPUTEST_HEIGHT, 1, 1, SDL_GPU_SAMPLECOUNT_1);
  t->copyA = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, rgba8, target, GPUTEST_WIDTH, GPUTEST_HEIGHT,
                         1, 1, SDL_GPU_SAMPLECOUNT_1);
  t->copyB = makeTexture(d, SDL_GPU_TEXTURETYPE_2D, rgba8, target, GPUTEST_WIDTH, GPUTEST_HEIGHT,
                         1, 1, SDL_GPU_SAMPLECOUNT_1);
  if (!t->out || !t->depth || !t->shadow || !t->hdrMsaa || !t->hdrDepth || !t->hdr ||
      !t->second || !t->copyA || !t->copyB) {
    gpuTestDestroy(t);
    return NULL;
  }

  SDL_GPUTransferBufferCreateInfo tb;
  SDL_zero(tb);
  tb.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  tb.size = GPUTEST_WIDTH * GPUTEST_HEIGHT * 4;
  t->download = SDL_CreateGPUTransferBuffer(d, &tb);
  t->pixels = SDL_malloc(tb.size);

  Uploader u;
  SDL_zero(u);
  u.device = d;
  u.size = 128 * 1024;
  tb.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  tb.size = u.size;
  u.transfer = SDL_CreateGPUTransferBuffer(d, &tb);
  u.pass = SDL_BeginGPUCopyPass(cmd);
  if (!t->download || !t->pixels || !u.transfer || !u.pass) {
    if (u.pass) SDL_EndGPUCopyPass(u.pass);
    SDL_ReleaseGPUTransferBuffer(d, u.transfer);
    gpuTestDestroy(t);
    return NULL;
  }
  makeMeshes(t, &u);
  makeTextures(t, &u);
  SDL_EndGPUCopyPass(u.pass);
  SDL_ReleaseGPUTransferBuffer(d, u.transfer);
  for (int i = 0; i < MESH_COUNT; i++) {
    if (!t->meshes[i].vertices || !t->meshes[i].indices) {
      gpuTestDestroy(t);
      return NULL;
    }
  }
  if (!t->array || !t->white || !t->fetch) {
    gpuTestDestroy(t);
    return NULL;
  }
  for (int i = 0; i < SAMP_COUNT; i++) {
    if (!t->samplers[i]) {
      gpuTestDestroy(t);
      return NULL;
    }
  }
  return t;
}

void gpuTestDestroy(GpuTest *t) {
  if (t == NULL) return;
  SDL_GPUDevice *d = t->device;
  for (int i = 0; i < PIPE_COUNT; i++) SDL_ReleaseGPUGraphicsPipeline(d, t->pipes[i]);
  SDL_GPUShader *shaders[] = {t->vert, t->frag, t->fragTwo, t->shadowFrag, t->screenVert, t->postFrag};
  for (size_t i = 0; i < SDL_arraysize(shaders); i++) SDL_ReleaseGPUShader(d, shaders[i]);
  for (int i = 0; i < MESH_COUNT; i++) {
    SDL_ReleaseGPUBuffer(d, t->meshes[i].vertices);
    SDL_ReleaseGPUBuffer(d, t->meshes[i].indices);
  }
  for (int i = 0; i < SAMP_COUNT; i++) SDL_ReleaseGPUSampler(d, t->samplers[i]);
  SDL_GPUTexture *textures[] = {t->array, t->white,  t->fetch,  t->out,   t->depth,
                                t->shadow, t->hdrMsaa, t->hdrDepth, t->hdr, t->second,
                                t->copyA, t->copyB,  t->sized,  t->sizedDepth};
  for (size_t i = 0; i < SDL_arraysize(textures); i++) SDL_ReleaseGPUTexture(d, textures[i]);
  SDL_ReleaseGPUTransferBuffer(d, t->download);
  SDL_free(t->pixels);
  SDL_free(t);
}

/* ---- Drawing ---- */

typedef struct Camera {
  float viewProj[16];
  float light[16];
} Camera;

static void cameraMake(Camera *c, float aspect, float spin) {
  float proj[16], view[16], eye[3] = {4.0f * SDL_sinf(spin) + 1.0f, 3.0f, 5.0f * SDL_cosf(spin)};
  float at[3] = {0.0f, -0.3f, 0.0f};
  matPerspective(proj, 0.9f, aspect, 0.5f, 30.0f);
  matLookAt(view, eye, at);
  matMul(c->viewProj, proj, view);
  float lightEye[3] = {-3.0f, 6.0f, 2.5f}, lightProj[16], lightView[16];
  matOrtho(lightProj, 5.0f, 0.5f, 20.0f);
  matLookAt(lightView, lightEye, at);
  matMul(c->light, lightProj, lightView);
}

static void bindMesh(SDL_GPURenderPass *pass, const Mesh *m) {
  SDL_GPUBufferBinding vb = {m->vertices, 0};
  SDL_GPUBufferBinding ib = {m->indices, 0};
  SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
  SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
}

static void bindTextures(GpuTest *t, SDL_GPURenderPass *pass, SDL_GPUSampler *arraySampler,
                         SDL_GPUTexture *slot1) {
  SDL_GPUTextureSamplerBinding v = {t->fetch, t->samplers[SAMP_NEAREST]};
  SDL_BindGPUVertexSamplers(pass, 0, &v, 1);
  SDL_GPUTextureSamplerBinding f[2] = {{t->array, arraySampler},
                                       {slot1 ? slot1 : t->white, t->samplers[SAMP_NEAREST]}};
  SDL_BindGPUFragmentSamplers(pass, 0, f, 2);
}

/* One mesh draw: model placed at pos, scaled, turned. */
static void drawMesh(GpuTest *t, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass,
                     const Camera *c, const Mesh *m, const float *pos, float scale, float turn,
                     const float *tint, const float *mode) {
  VertexUniforms vu;
  float rot[16], model[16];
  matRotateY(rot, turn);
  SDL_memcpy(model, rot, sizeof model);
  for (int i = 0; i < 3; i++) {
    model[i * 4 + 0] *= scale;
    model[i * 4 + 1] *= scale;
    model[i * 4 + 2] *= scale;
  }
  model[12] = pos[0];
  model[13] = pos[1];
  model[14] = pos[2];
  matMul(vu.mvp, c->viewProj, model);
  matMul(vu.light, c->light, model);
  vu.offset[0] = vu.offset[1] = vu.offset[2] = 0.0f;
  vu.offset[3] = pos[3];
  vu.scale[0] = vu.scale[1] = vu.scale[2] = vu.scale[3] = 1.0f;
  FragmentUniforms fu;
  SDL_memcpy(fu.tint, tint, sizeof fu.tint);
  SDL_memcpy(fu.mode, mode, sizeof fu.mode);
  SDL_PushGPUVertexUniformData(cmd, 0, &vu, sizeof vu);
  SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof fu);
  bindMesh(pass, m);
  SDL_DrawGPUIndexedPrimitives(pass, m->count, 1, 0, 0, 0);
  t->draws++;
}

static SDL_GPURenderPass *beginMain(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *colour,
                                    SDL_GPUTexture *depth, float r, float g, float b) {
  SDL_GPUColorTargetInfo ct;
  SDL_zero(ct);
  ct.texture = colour;
  ct.load_op = SDL_GPU_LOADOP_CLEAR;
  ct.store_op = SDL_GPU_STOREOP_STORE;
  ct.clear_color.r = r;
  ct.clear_color.g = g;
  ct.clear_color.b = b;
  ct.clear_color.a = 1.0f;
  SDL_GPUDepthStencilTargetInfo dt;
  SDL_zero(dt);
  dt.texture = depth;
  dt.load_op = SDL_GPU_LOADOP_CLEAR;
  dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
  dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  dt.clear_depth = 1.0f;
  return SDL_BeginGPURenderPass(cmd, &ct, 1, depth ? &dt : NULL);
}

static const float kWhite[4] = {1, 1, 1, 1};
static const float kPlain[4] = {0, 0, 0, 0};

/* The cube and its ground, as the plain scenes show them. */
static void drawWorld(GpuTest *t, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass,
                      const Camera *c, float turn, const float *mode) {
  const float ground[4] = {0, 0, 0, 0};
  const float cube[4] = {0, 0, 0, 0};
  drawMesh(t, cmd, pass, c, &t->meshes[MESH_GROUND], ground, 1.0f, 0.0f, kWhite, mode);
  drawMesh(t, cmd, pass, c, &t->meshes[MESH_CUBE], cube, 1.0f, turn, kWhite, mode);
}

static void post(GpuTest *t, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *src,
                 SDL_GPUTexture *second, float scale, float secondScale) {
  SDL_GPUColorTargetInfo ct;
  SDL_zero(ct);
  ct.texture = t->out;
  ct.load_op = SDL_GPU_LOADOP_DONT_CARE;
  ct.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, NULL);
  if (pass == NULL) return;
  SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_POST]);
  SDL_GPUTextureSamplerBinding f[2] = {{src, t->samplers[SAMP_LINEAR]},
                                       {second ? second : src, t->samplers[SAMP_NEAREST]}};
  SDL_BindGPUFragmentSamplers(pass, 0, f, 2);
  float u[4] = {scale, second ? 1.0f : 0.0f, secondScale, 0.0f};
  SDL_PushGPUFragmentUniformData(cmd, 0, u, sizeof u);
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  t->draws++;
  SDL_EndGPURenderPass(pass);
}

static void sceneShadow(GpuTest *t, SDL_GPUCommandBuffer *cmd, const Camera *c, float turn) {
  /* The depth pass, from the light. */
  SDL_GPUDepthStencilTargetInfo dt;
  SDL_zero(dt);
  dt.texture = t->shadow;
  dt.load_op = SDL_GPU_LOADOP_CLEAR;
  dt.store_op = SDL_GPU_STOREOP_STORE;
  dt.clear_depth = 1.0f;
  SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &dt);
  if (pass == NULL) return;
  Camera fromLight = *c;
  SDL_memcpy(fromLight.viewProj, c->light, sizeof c->light);
  SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_SHADOW]);
  SDL_GPUTextureSamplerBinding v = {t->fetch, t->samplers[SAMP_NEAREST]};
  SDL_BindGPUVertexSamplers(pass, 0, &v, 1);
  drawWorld(t, cmd, pass, &fromLight, turn, kPlain);
  const float side[4] = {1.6f, 0.0f, -1.2f, 0.0f};
  drawMesh(t, cmd, pass, &fromLight, &t->meshes[MESH_CUBE], side, 0.5f, 0.3f, kWhite, kPlain);
  SDL_EndGPURenderPass(pass);

  /* The picture, reading the shadow map in fragment slot 1. */
  pass = beginMain(cmd, t->out, t->depth, 0.45f, 0.55f, 0.7f);
  if (pass == NULL) return;
  SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH]);
  bindTextures(t, pass, t->samplers[SAMP_LINEAR], t->shadow);
  const float shadowed[4] = {0.0f, 0.0f, 1.0f, 0.0f};
  drawWorld(t, cmd, pass, c, turn, shadowed);
  SDL_EndGPURenderPass(pass);

  /* Another pass on top: the same slot holds a plain white texture. */
  SDL_GPUColorTargetInfo ct;
  SDL_zero(ct);
  ct.texture = t->out;
  ct.load_op = SDL_GPU_LOADOP_LOAD;
  ct.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPUDepthStencilTargetInfo d2;
  SDL_zero(d2);
  d2.texture = t->depth;
  d2.load_op = SDL_GPU_LOADOP_CLEAR;
  d2.store_op = SDL_GPU_STOREOP_DONT_CARE;
  d2.clear_depth = 1.0f;
  pass = SDL_BeginGPURenderPass(cmd, &ct, 1, &d2);
  if (pass == NULL) return;
  SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH]);
  bindTextures(t, pass, t->samplers[SAMP_LINEAR], t->white);
  const float side2[4] = {1.6f, 0.0f, -1.2f, 0.0f};
  drawMesh(t, cmd, pass, c, &t->meshes[MESH_CUBE], side2, 0.5f, 0.3f, kWhite, shadowed);
  SDL_EndGPURenderPass(pass);
}

static void sizedTargets(GpuTest *t, Uint32 w, Uint32 h) {
  if (t->sized != NULL && t->sizedW == w && t->sizedH == h) return;
  SDL_ReleaseGPUTexture(t->device, t->sized);
  SDL_ReleaseGPUTexture(t->device, t->sizedDepth);
  t->sized = makeTexture(t->device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                         SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, w, h, 1,
                         1, SDL_GPU_SAMPLECOUNT_1);
  t->sizedDepth = makeTexture(t->device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                              SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, w, h, 1, 1,
                              SDL_GPU_SAMPLECOUNT_1);
  t->sizedW = w;
  t->sizedH = h;
}

SDL_GPUTexture *gpuTestDraw(GpuTest *t, int scene, int frame, SDL_GPUCommandBuffer *cmd) {
  const char *name = gpuTestSceneName(scene);
  if (t == NULL || name == NULL || cmd == NULL) {
    SDL_SetError("No such scene");
    return NULL;
  }
  t->draws = 0;
  float turn = 0.6f + (float)frame * 0.05f;
  Camera c;
  cameraMake(&c, (float)GPUTEST_WIDTH / (float)GPUTEST_HEIGHT, 0.3f);
  /* Fragment slot 1 is pushed once and stays for every draw after. */
  const float global[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  SDL_PushGPUFragmentUniformData(cmd, 1, global, sizeof global);
  SDL_GPURenderPass *pass = NULL;

  if (SDL_strcmp(name, "clear") == 0) {
    pass = beginMain(cmd, t->out, NULL, 0.2f, 0.4f, 0.6f);
    if (pass) SDL_EndGPURenderPass(pass);
  } else if (SDL_strcmp(name, "mesh") == 0) {
    pass = beginMain(cmd, t->out, t->depth, 0.1f, 0.1f, 0.15f);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH]);
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    drawWorld(t, cmd, pass, &c, turn, kPlain);
    /* A second cube through the first: the depth test cuts them. */
    const float at[4] = {0.6f, 0.2f, 0.5f, 0.0f};
    drawMesh(t, cmd, pass, &c, &t->meshes[MESH_CUBE], at, 0.7f, -turn * 1.7f, kWhite, kPlain);
    SDL_EndGPURenderPass(pass);
  } else if (SDL_strcmp(name, "uniforms") == 0 || SDL_strcmp(name, "draws2000") == 0) {
    bool big = name[0] == 'd';
    int across = big ? 45 : GRID;
    int count = big ? 2000 : GRID * GRID;
    const float dim[4] = {0.9f, 0.95f, 1.0f, 1.0f};
    SDL_PushGPUFragmentUniformData(cmd, 1, dim, sizeof dim);
    pass = beginMain(cmd, t->out, t->depth, 0.05f, 0.05f, 0.08f);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH]);
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    Camera top;
    cameraMake(&top, (float)GPUTEST_WIDTH / (float)GPUTEST_HEIGHT, 0.0f);
    for (int i = 0; i < count; i++) {
      int x = i % across, z = i / across;
      float spread = 6.0f / (float)across;
      float pos[4] = {-3.0f + spread * ((float)x + 0.5f), -0.7f,
                      -3.0f + spread * ((float)z + 0.5f), 0.0f};
      float tint[4] = {0.3f + 0.7f * (float)x / (float)across,
                       0.3f + 0.7f * (float)z / (float)across,
                       0.5f + 0.5f * SDL_sinf((float)(i + frame) * 0.3f), 1.0f};
      drawMesh(t, cmd, pass, &top, &t->meshes[MESH_CUBE], pos, spread * 0.4f,
               (float)i * 0.2f + turn, tint, kPlain);
    }
    SDL_EndGPURenderPass(pass);
  } else if (SDL_strcmp(name, "textures") == 0) {
    pass = beginMain(cmd, t->out, t->depth, 0.15f, 0.15f, 0.15f);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH_NONE]);
    Camera flat;
    float proj[16], view[16], eye[3] = {0.0f, 1.2f, 4.0f}, at[3] = {0.0f, 0.0f, 0.0f};
    matPerspective(proj, 0.9f, (float)GPUTEST_WIDTH / (float)GPUTEST_HEIGHT, 0.5f, 30.0f);
    matLookAt(view, eye, at);
    matMul(flat.viewProj, proj, view);
    matIdentity(flat.light);
    for (int s = 0; s < SAMP_COUNT; s++) {
      bindTextures(t, pass, t->samplers[s], NULL);
      /* Each quad leans back so its far end reads smaller mip levels. */
      VertexUniforms vu;
      float model[16], tilt[16], place[16];
      matRotateX(tilt, -1.15f);
      matIdentity(place);
      place[12] = -2.25f + 1.5f * (float)s;
      place[13] = -0.4f;
      place[14] = -3.0f;
      matMul(model, place, tilt);
      for (int k = 0; k < 3; k++) {
        model[k] *= 0.7f;
        model[4 + k] *= 2.4f;
      }
      matMul(vu.mvp, flat.viewProj, model);
      matIdentity(vu.light);
      SDL_zeroa(vu.offset);
      vu.scale[0] = vu.scale[1] = vu.scale[2] = vu.scale[3] = 1.0f;
      FragmentUniforms fu;
      SDL_memcpy(fu.tint, kWhite, sizeof fu.tint);
      fu.mode[0] = 1.0f;
      fu.mode[1] = (float)(s % ARRAY_LAYERS);
      fu.mode[2] = fu.mode[3] = 0.0f;
      if (s == SAMP_REPEAT) {
        /* The ground's texture places run 0..4, where repeating shows:
           laid flat in the same place. */
        matIdentity(model);
        model[0] = 0.7f / 4.0f;
        model[10] = 2.4f / 4.0f;
        model[12] = place[12];
        model[13] = 0.6f;
        model[14] = place[14];
        matMul(vu.mvp, flat.viewProj, model);
      }
      SDL_PushGPUVertexUniformData(cmd, 0, &vu, sizeof vu);
      SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof fu);
      bindMesh(pass, s == SAMP_REPEAT ? &t->meshes[MESH_GROUND] : &t->meshes[MESH_QUAD]);
      SDL_DrawGPUIndexedPrimitives(pass, 6, 1, 0, 0, 0);
      t->draws++;
    }
    SDL_EndGPURenderPass(pass);
  } else if (SDL_strcmp(name, "blend") == 0) {
    pass = beginMain(cmd, t->out, t->depth, 0.1f, 0.1f, 0.12f);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH]);
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    drawWorld(t, cmd, pass, &c, turn, kPlain);
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_BLEND]);
    static const float tints[3][4] = {{1, 0.2f, 0.2f, 1}, {0.2f, 1, 0.2f, 1}, {0.2f, 0.3f, 1, 1}};
    for (int i = 0; i < 3; i++) {
      float pos[4] = {-0.8f + 0.8f * (float)i, 0.3f, 1.6f - 0.4f * (float)i, 0.0f};
      float mode[4] = {0.0f, 0.0f, 0.0f, 0.35f + 0.2f * (float)i};
      drawMesh(t, cmd, pass, &c, &t->meshes[MESH_QUAD], pos, 0.9f, 0.0f, tints[i], mode);
    }
    SDL_EndGPURenderPass(pass);
  } else if (SDL_strcmp(name, "cull") == 0) {
    pass = beginMain(cmd, t->out, t->depth, 0.12f, 0.1f, 0.1f);
    if (!pass) return NULL;
    static const int pipes[3] = {PIPE_MESH, PIPE_MESH_FRONT, PIPE_MESH_NONE};
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    for (int i = 0; i < 3; i++) {
      SDL_BindGPUGraphicsPipeline(pass, t->pipes[pipes[i]]);
      float pos[4] = {-2.2f + 2.2f * (float)i, 0.0f, 0.0f, 0.0f};
      drawMesh(t, cmd, pass, &c, &t->meshes[MESH_CUBE], pos, 0.8f, turn, kWhite, kPlain);
      /* A quad seen from behind (its back faces the camera when turned). */
      float back[4] = {-2.2f + 2.2f * (float)i, 1.4f, 0.0f, 0.0f};
      drawMesh(t, cmd, pass, &c, &t->meshes[MESH_QUAD], back, 0.4f, 3.14159f, kWhite, kPlain);
    }
    SDL_EndGPURenderPass(pass);
  } else if (SDL_strcmp(name, "shadow") == 0) {
    sceneShadow(t, cmd, &c, turn);
  } else if (SDL_strcmp(name, "msaa") == 0) {
    SDL_GPUColorTargetInfo ct;
    SDL_zero(ct);
    ct.texture = t->hdrMsaa;
    ct.load_op = SDL_GPU_LOADOP_CLEAR;
    ct.store_op = SDL_GPU_STOREOP_RESOLVE;
    ct.resolve_texture = t->hdr;
    ct.clear_color.r = 0.2f;
    ct.clear_color.g = 0.2f;
    ct.clear_color.b = 0.3f;
    ct.clear_color.a = 1.0f;
    SDL_GPUDepthStencilTargetInfo dt;
    SDL_zero(dt);
    dt.texture = t->hdrDepth;
    dt.load_op = SDL_GPU_LOADOP_CLEAR;
    dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
    dt.clear_depth = 1.0f;
    pass = SDL_BeginGPURenderPass(cmd, &ct, 1, &dt);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_HDR]);
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    /* Twice too bright: the finishing pass halves it, which a target
       clamped to 1 could not give back. */
    const float bright[4] = {2.0f, 2.0f, 2.0f, 1.0f};
    const float ground[4] = {0, 0, 0, 0}, cube[4] = {0, 0, 0, 0};
    drawMesh(t, cmd, pass, &c, &t->meshes[MESH_GROUND], ground, 1.0f, 0.0f, bright, kPlain);
    drawMesh(t, cmd, pass, &c, &t->meshes[MESH_CUBE], cube, 1.0f, turn, bright, kPlain);
    SDL_EndGPURenderPass(pass);
    post(t, cmd, t->hdr, NULL, 0.5f, 0.0f);
  } else if (SDL_strcmp(name, "targets") == 0) {
    SDL_GPUColorTargetInfo ct[2];
    SDL_zero(ct);
    ct[0].texture = t->copyA;
    ct[0].load_op = SDL_GPU_LOADOP_CLEAR;
    ct[0].store_op = SDL_GPU_STOREOP_STORE;
    ct[0].clear_color.r = ct[0].clear_color.g = 0.1f;
    ct[0].clear_color.b = 0.2f;
    ct[0].clear_color.a = 1.0f;
    ct[1].texture = t->second;
    ct[1].load_op = SDL_GPU_LOADOP_CLEAR;
    ct[1].store_op = SDL_GPU_STOREOP_STORE;
    ct[1].clear_color.r = 30.0f;
    SDL_GPUDepthStencilTargetInfo dt;
    SDL_zero(dt);
    dt.texture = t->depth;
    dt.load_op = SDL_GPU_LOADOP_CLEAR;
    dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
    dt.clear_depth = 1.0f;
    pass = SDL_BeginGPURenderPass(cmd, ct, 2, &dt);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_TWO]);
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    drawWorld(t, cmd, pass, &c, turn, kPlain);
    SDL_EndGPURenderPass(pass);
    post(t, cmd, t->copyA, t->second, 1.0f, 1.0f / 12.0f);
  } else if (SDL_strcmp(name, "fetch") == 0) {
    pass = beginMain(cmd, t->out, t->depth, 0.1f, 0.12f, 0.1f);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH_NONE]);
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    const float lifted[4] = {0.0f, 0.3f, 0.0f, 1.0f};
    drawMesh(t, cmd, pass, &c, &t->meshes[MESH_RIBBON], lifted, 1.0f, 0.0f, kWhite, kPlain);
    SDL_EndGPURenderPass(pass);
  } else if (SDL_strcmp(name, "copy") == 0) {
    pass = beginMain(cmd, t->copyA, t->depth, 0.25f, 0.1f, 0.1f);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH]);
    bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
    drawWorld(t, cmd, pass, &c, turn, kPlain);
    SDL_EndGPURenderPass(pass);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) return NULL;
    /* The whole picture, moved 40 pixels right; then layer 1 of the array
       texture, level 0, into the top left corner. */
    SDL_GPUTextureLocation from, to;
    SDL_zero(from);
    SDL_zero(to);
    from.texture = t->copyA;
    to.texture = t->copyB;
    to.x = 40;
    SDL_CopyGPUTextureToTexture(copy, &from, &to, GPUTEST_WIDTH - 40, GPUTEST_HEIGHT, 1, false);
    from.texture = t->copyA;
    to.x = 0;
    from.x = GPUTEST_WIDTH - 40;
    SDL_CopyGPUTextureToTexture(copy, &from, &to, 40, GPUTEST_HEIGHT, 1, false);
    SDL_zero(from);
    from.texture = t->array;
    from.layer = 1;
    to.x = 8;
    to.y = 8;
    SDL_CopyGPUTextureToTexture(copy, &from, &to, ARRAY_SIZE, ARRAY_SIZE, 1, false);
    SDL_EndGPUCopyPass(copy);
    post(t, cmd, t->copyB, NULL, 1.0f, 0.0f);
  } else if (SDL_strcmp(name, "resize") == 0) {
    Uint32 w = 96 + (Uint32)((frame * 37) % 224);
    Uint32 h = 72 + (Uint32)((frame * 23) % 168);
    sizedTargets(t, w, h);
    if (!t->sized || !t->sizedDepth) return NULL;
    Camera sc;
    cameraMake(&sc, (float)w / (float)h, 0.3f);
    pass = beginMain(cmd, t->sized, t->sizedDepth, 0.1f, 0.2f, 0.1f);
    if (!pass) return NULL;
    SDL_BindGPUGraphicsPipeline(pass, t->pipes[PIPE_MESH]);
    bindTextures(t, pass, t->samplers[SAMP_NEAREST], NULL);
    const float textured[4] = {1.0f, 2.0f, 0.0f, 0.0f};
    drawWorld(t, cmd, pass, &sc, turn, textured);
    SDL_EndGPURenderPass(pass);
    post(t, cmd, t->sized, NULL, 1.0f, 0.0f);
  }
  return t->out;
}

void gpuTestDownload(GpuTest *t, SDL_GPUCommandBuffer *cmd) {
  SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
  if (copy == NULL) return;
  SDL_GPUTextureRegion from;
  SDL_zero(from);
  from.texture = t->out;
  from.w = GPUTEST_WIDTH;
  from.h = GPUTEST_HEIGHT;
  from.d = 1;
  SDL_GPUTextureTransferInfo to;
  SDL_zero(to);
  to.transfer_buffer = t->download;
  SDL_DownloadFromGPUTexture(copy, &from, &to);
  SDL_EndGPUCopyPass(copy);
}

const Uint8 *gpuTestPixels(GpuTest *t) {
  const Uint8 *p = SDL_MapGPUTransferBuffer(t->device, t->download, false);
  if (p == NULL) return NULL;
  SDL_memcpy(t->pixels, p, GPUTEST_WIDTH * GPUTEST_HEIGHT * 4);
  SDL_UnmapGPUTransferBuffer(t->device, t->download);
  return t->pixels;
}

SDL_GPUGraphicsPipeline *gpuTestMakePipeline(GpuTest *t, int variant) {
  PipeDesc p;
  SDL_zero(p);
  p.vert = t->vert;
  p.frag = t->frag;
  p.cull = SDL_GPU_CULLMODE_BACK;
  p.depth = p.depthWrite = p.meshInput = true;
  p.colourTargets = 1;
  p.formats[0] = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  p.samples = SDL_GPU_SAMPLECOUNT_1;
  p.bias = true;
  s_biasVariant = (float)variant;
  SDL_GPUGraphicsPipeline *made = makePipeline(t->device, &p);
  s_biasVariant = 0.0f;
  return made;
}

void gpuTestDrawWith(GpuTest *t, SDL_GPUCommandBuffer *cmd, SDL_GPUGraphicsPipeline *pipeline) {
  Camera c;
  cameraMake(&c, (float)GPUTEST_WIDTH / (float)GPUTEST_HEIGHT, 0.3f);
  const float global[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  SDL_PushGPUFragmentUniformData(cmd, 1, global, sizeof global);
  SDL_GPURenderPass *pass = beginMain(cmd, t->out, t->depth, 0.1f, 0.1f, 0.15f);
  if (pass == NULL) return;
  SDL_BindGPUGraphicsPipeline(pass, pipeline);
  bindTextures(t, pass, t->samplers[SAMP_LINEAR], NULL);
  drawWorld(t, cmd, pass, &c, 0.6f, kPlain);
  SDL_EndGPURenderPass(pass);
}

int gpuTestDrawCount(GpuTest *t) { return t ? t->draws : 0; }
