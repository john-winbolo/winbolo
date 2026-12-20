/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          sdl_gpu_web
 * Filename:      sdl_gpu_web.h
 * Purpose:
 *   SDL's GPU API (SDL3/SDL_gpu.h) on WebGPU, for the web
 *   client, which links an SDL whose GPU functions have no
 *   driver that works in a browser.
 *
 *   A file that calls SDL's GPU functions is compiled with
 *   this header included ahead of everything else (the web
 *   build's -include option), and needs no change: each SDL
 *   GPU function name below becomes WebSDL_<rest of the
 *   name> before SDL_gpu.h is read, so SDL's own prototypes
 *   declare these functions, with SDL's own types, and the
 *   calls reach sdl_gpu_web.c rather than SDL's library.
 *   The handle types are SDL's own (SDL_GPUDevice,
 *   SDL_GPUTexture, ...), completed in sdl_gpu_web.c.
 *
 *   Once SDL's own WebGPU driver is in the SDL the web build
 *   uses, sdl_gpu_web.h and sdl_gpu_web.c are deleted, with
 *   the -include option and their lines in the web build,
 *   and callers compile against SDL as they are.
 *
 *   What the web needs that SDL's API has no call for
 *   (putting a picture on the page's canvas, waiting for the
 *   browser to hand over a device) is in webgpu_page.h, with
 *   names of our own.
 *
 *   Rules a caller sees, as SDL's WebGPU driver has them:
 *   - Shaders are WGSL (SDL_GPU_SHADERFORMAT_WGSL), the
 *     code being the WGSL text. A vertex shader's textures
 *     and samplers are in @group(0) and its uniform blocks
 *     in @group(1); a fragment shader's in @group(2) and
 *     @group(3). Texture slot n is @binding(2n) and its
 *     sampler @binding(2n + 1); uniform slot n is
 *     @binding(n).
 *   - Sample counts are 1 and 4: 2 and 8 are reported as
 *     unsupported, and a texture or pipeline asked for with
 *     them gets 4.
 *   - Waiting on a fence (SDL_WaitForGPUFences,
 *     SDL_WaitForGPUIdle) lets the browser run until the GPU
 *     has passed it, through Asyncify, which the page's own
 *     loop runs on; it fails after two minutes, and anywhere
 *     Asyncify cannot stop the C stack. A frame loop should
 *     still poll with SDL_QueryGPUFence rather than wait.
 *********************************************************/

#ifndef SDL_GPU_WEB_H
#define SDL_GPU_WEB_H

#ifndef __EMSCRIPTEN__
#error "sdl_gpu_web.h is for the web build only"
#endif

#ifdef SDL_gpu_h_
#error "sdl_gpu_web.h must be read before SDL3/SDL_gpu.h (use the compiler's -include)"
#endif

#define SDL_GPUSupportsShaderFormats WebSDL_GPUSupportsShaderFormats
#define SDL_GPUSupportsProperties WebSDL_GPUSupportsProperties
#define SDL_CreateGPUDevice WebSDL_CreateGPUDevice
#define SDL_CreateGPUDeviceWithProperties WebSDL_CreateGPUDeviceWithProperties
#define SDL_DestroyGPUDevice WebSDL_DestroyGPUDevice
#define SDL_GetNumGPUDrivers WebSDL_GetNumGPUDrivers
#define SDL_GetGPUDriver WebSDL_GetGPUDriver
#define SDL_GetGPUDeviceDriver WebSDL_GetGPUDeviceDriver
#define SDL_GetGPUShaderFormats WebSDL_GetGPUShaderFormats
#define SDL_GetGPUDeviceProperties WebSDL_GetGPUDeviceProperties
#define SDL_CreateGPUComputePipeline WebSDL_CreateGPUComputePipeline
#define SDL_CreateGPUGraphicsPipeline WebSDL_CreateGPUGraphicsPipeline
#define SDL_CreateGPUSampler WebSDL_CreateGPUSampler
#define SDL_CreateGPUShader WebSDL_CreateGPUShader
#define SDL_CreateGPUTexture WebSDL_CreateGPUTexture
#define SDL_CreateGPUBuffer WebSDL_CreateGPUBuffer
#define SDL_CreateGPUTransferBuffer WebSDL_CreateGPUTransferBuffer
#define SDL_SetGPUBufferName WebSDL_SetGPUBufferName
#define SDL_SetGPUTextureName WebSDL_SetGPUTextureName
#define SDL_InsertGPUDebugLabel WebSDL_InsertGPUDebugLabel
#define SDL_PushGPUDebugGroup WebSDL_PushGPUDebugGroup
#define SDL_PopGPUDebugGroup WebSDL_PopGPUDebugGroup
#define SDL_ReleaseGPUTexture WebSDL_ReleaseGPUTexture
#define SDL_ReleaseGPUSampler WebSDL_ReleaseGPUSampler
#define SDL_ReleaseGPUBuffer WebSDL_ReleaseGPUBuffer
#define SDL_ReleaseGPUTransferBuffer WebSDL_ReleaseGPUTransferBuffer
#define SDL_ReleaseGPUComputePipeline WebSDL_ReleaseGPUComputePipeline
#define SDL_ReleaseGPUShader WebSDL_ReleaseGPUShader
#define SDL_ReleaseGPUGraphicsPipeline WebSDL_ReleaseGPUGraphicsPipeline
#define SDL_AcquireGPUCommandBuffer WebSDL_AcquireGPUCommandBuffer
#define SDL_PushGPUVertexUniformData WebSDL_PushGPUVertexUniformData
#define SDL_PushGPUFragmentUniformData WebSDL_PushGPUFragmentUniformData
#define SDL_PushGPUComputeUniformData WebSDL_PushGPUComputeUniformData
#define SDL_BeginGPURenderPass WebSDL_BeginGPURenderPass
#define SDL_BindGPUGraphicsPipeline WebSDL_BindGPUGraphicsPipeline
#define SDL_SetGPUViewport WebSDL_SetGPUViewport
#define SDL_SetGPUScissor WebSDL_SetGPUScissor
#define SDL_SetGPUBlendConstants WebSDL_SetGPUBlendConstants
#define SDL_SetGPUStencilReference WebSDL_SetGPUStencilReference
#define SDL_BindGPUVertexBuffers WebSDL_BindGPUVertexBuffers
#define SDL_BindGPUIndexBuffer WebSDL_BindGPUIndexBuffer
#define SDL_BindGPUVertexSamplers WebSDL_BindGPUVertexSamplers
#define SDL_BindGPUVertexStorageTextures WebSDL_BindGPUVertexStorageTextures
#define SDL_BindGPUVertexStorageBuffers WebSDL_BindGPUVertexStorageBuffers
#define SDL_BindGPUFragmentSamplers WebSDL_BindGPUFragmentSamplers
#define SDL_BindGPUFragmentStorageTextures WebSDL_BindGPUFragmentStorageTextures
#define SDL_BindGPUFragmentStorageBuffers WebSDL_BindGPUFragmentStorageBuffers
#define SDL_DrawGPUIndexedPrimitives WebSDL_DrawGPUIndexedPrimitives
#define SDL_DrawGPUPrimitives WebSDL_DrawGPUPrimitives
#define SDL_DrawGPUPrimitivesIndirect WebSDL_DrawGPUPrimitivesIndirect
#define SDL_DrawGPUIndexedPrimitivesIndirect WebSDL_DrawGPUIndexedPrimitivesIndirect
#define SDL_EndGPURenderPass WebSDL_EndGPURenderPass
#define SDL_BeginGPUComputePass WebSDL_BeginGPUComputePass
#define SDL_BindGPUComputePipeline WebSDL_BindGPUComputePipeline
#define SDL_BindGPUComputeSamplers WebSDL_BindGPUComputeSamplers
#define SDL_BindGPUComputeStorageTextures WebSDL_BindGPUComputeStorageTextures
#define SDL_BindGPUComputeStorageBuffers WebSDL_BindGPUComputeStorageBuffers
#define SDL_DispatchGPUCompute WebSDL_DispatchGPUCompute
#define SDL_DispatchGPUComputeIndirect WebSDL_DispatchGPUComputeIndirect
#define SDL_EndGPUComputePass WebSDL_EndGPUComputePass
#define SDL_MapGPUTransferBuffer WebSDL_MapGPUTransferBuffer
#define SDL_UnmapGPUTransferBuffer WebSDL_UnmapGPUTransferBuffer
#define SDL_BeginGPUCopyPass WebSDL_BeginGPUCopyPass
#define SDL_UploadToGPUTexture WebSDL_UploadToGPUTexture
#define SDL_UploadToGPUBuffer WebSDL_UploadToGPUBuffer
#define SDL_CopyGPUTextureToTexture WebSDL_CopyGPUTextureToTexture
#define SDL_CopyGPUBufferToBuffer WebSDL_CopyGPUBufferToBuffer
#define SDL_DownloadFromGPUTexture WebSDL_DownloadFromGPUTexture
#define SDL_DownloadFromGPUBuffer WebSDL_DownloadFromGPUBuffer
#define SDL_EndGPUCopyPass WebSDL_EndGPUCopyPass
#define SDL_GenerateMipmapsForGPUTexture WebSDL_GenerateMipmapsForGPUTexture
#define SDL_BlitGPUTexture WebSDL_BlitGPUTexture
#define SDL_WindowSupportsGPUSwapchainComposition WebSDL_WindowSupportsGPUSwapchainComposition
#define SDL_WindowSupportsGPUPresentMode WebSDL_WindowSupportsGPUPresentMode
#define SDL_ClaimWindowForGPUDevice WebSDL_ClaimWindowForGPUDevice
#define SDL_ReleaseWindowFromGPUDevice WebSDL_ReleaseWindowFromGPUDevice
#define SDL_SetGPUSwapchainParameters WebSDL_SetGPUSwapchainParameters
#define SDL_SetGPUAllowedFramesInFlight WebSDL_SetGPUAllowedFramesInFlight
#define SDL_GetGPUSwapchainTextureFormat WebSDL_GetGPUSwapchainTextureFormat
#define SDL_AcquireGPUSwapchainTexture WebSDL_AcquireGPUSwapchainTexture
#define SDL_WaitForGPUSwapchain WebSDL_WaitForGPUSwapchain
#define SDL_WaitAndAcquireGPUSwapchainTexture WebSDL_WaitAndAcquireGPUSwapchainTexture
#define SDL_SubmitGPUCommandBuffer WebSDL_SubmitGPUCommandBuffer
#define SDL_SubmitGPUCommandBufferAndAcquireFence WebSDL_SubmitGPUCommandBufferAndAcquireFence
#define SDL_CancelGPUCommandBuffer WebSDL_CancelGPUCommandBuffer
#define SDL_WaitForGPUIdle WebSDL_WaitForGPUIdle
#define SDL_WaitForGPUFences WebSDL_WaitForGPUFences
#define SDL_QueryGPUFence WebSDL_QueryGPUFence
#define SDL_ReleaseGPUFence WebSDL_ReleaseGPUFence
#define SDL_GPUTextureFormatTexelBlockSize WebSDL_GPUTextureFormatTexelBlockSize
#define SDL_GPUTextureSupportsFormat WebSDL_GPUTextureSupportsFormat
#define SDL_GPUTextureSupportsSampleCount WebSDL_GPUTextureSupportsSampleCount
#define SDL_CalculateGPUTextureFormatSize WebSDL_CalculateGPUTextureFormatSize
#define SDL_GetPixelFormatFromGPUTextureFormat WebSDL_GetPixelFormatFromGPUTextureFormat
#define SDL_GetGPUTextureFormatFromPixelFormat WebSDL_GetGPUTextureFormatFromPixelFormat

/* One of SDL's 2D renderer calls, for the way a GPU picture reaches the 2D
   renderer (SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER): the web's 2D
   renderer is WebGL and cannot draw from a GPU texture, so such a texture
   comes back as a 1x1 stand-in carrying the GPU texture in its property
   WEBSDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, for the page to show itself
   (webgpu_page.h). Every other texture is made as SDL makes it. */
#define SDL_CreateTextureWithProperties WebSDL_CreateTextureWithProperties
#define WEBSDL_PROP_TEXTURE_GPU_TEXTURE_POINTER "WebSDL.texture.gpu_texture"

/* A device property of the web's own, for SDL_CreateGPUDeviceWithProperties:
   true has the browser build each graphics pipeline in the background, so
   making one never holds up the page; the handle comes back at once and its
   draws are left out until it has come (sdl_gpu_web_internal.h tells when).
   False, or unset, makes them as SDL does, at once. */
#define WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_IN_BACKGROUND_BOOLEAN \
  "WebSDL.gpu.device.create.pipelines_in_background"

/* With the one above: true hands the browser one such pipeline at a time,
   the next a little after the last has come, rather than all as they are
   made. A browser that builds pipelines on the thread its WebGL also needs
   is held, and the page with it, until the last of those asked for at once
   is built; one at a time the page goes on between them. A browser that
   keeps a built shader for the next pipeline builds it once, where asked
   for at once it may build it for each side by side. False, or unset,
   hands each over as it is made. */
#define WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_ONE_AT_A_TIME_BOOLEAN \
  "WebSDL.gpu.device.create.pipelines_one_at_a_time"

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_render.h>

/* Names from a later SDL (3.6) than the one the web build uses, under the
   same names and values, for WGSL shaders. A newer SDL_gpu.h defines them
   itself. */
#ifndef SDL_GPU_SHADERFORMAT_WGSL
#define SDL_GPU_SHADERFORMAT_WGSL (1u << 6)
#endif
#ifndef SDL_PROP_GPU_DEVICE_CREATE_SHADERS_WGSL_BOOLEAN
#define SDL_PROP_GPU_DEVICE_CREATE_SHADERS_WGSL_BOOLEAN \
  "SDL.gpu.device.create.shaders.wgsl"
#endif

#endif /* SDL_GPU_WEB_H */
