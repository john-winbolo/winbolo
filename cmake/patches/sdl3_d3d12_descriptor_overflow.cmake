# Stop SDL's Direct3D 12 GPU backend writing past its descriptor heaps.
#
# Each draw copies its sampler and texture descriptors into the command
# buffer's shader-visible heaps (2048 samplers, 65536 views). SDL 3.4.22, and
# SDL main as of December 2026, swaps to fresh heaps only when the heap is
# already full before a write starts (D3D12_INTERNAL_WriteGPUDescriptors,
# "FIXME: need to error on overflow"). A write of several descriptors that
# starts a few short of the end runs past it, and CopyDescriptorsSimple then
# writes into the page after the heap: EXCEPTION_ACCESS_VIOLATION (WRITE to a
# page-aligned address) in the GPU driver under SDL_DrawGPUIndexedPrimitives.
# The 3D view binds eight fragment samplers and one vertex sampler for each
# draw (scene3dDrawRange): nine a draw, which 2048 is not a multiple of, so a
# busy frame keeps landing a write across the end of the sampler heap.
#
# Two changes:
#  1. WriteGPUDescriptors swaps heaps when the whole write would not fit, not
#     only when the heap is already full.
#  2. BindGraphicsResources works out what the draw is about to write and, if
#     it would not all fit, swaps heaps before writing any table and writes
#     every table again. Without that, a swap in the middle of a draw leaves
#     the tables already set pointing into heaps that are no longer bound.
#
# Run with -P from the SDL source dir at configure time, after
# FetchContent_MakeAvailable(sdl3). Idempotent: an already-patched file is left
# alone. Fails if the file has neither form (the SDL pin moved: look again).
set(_f "src/gpu/d3d12/SDL_gpu_d3d12.c")
set(_mark "WinBolo patch sdl3_d3d12_descriptor_overflow")
file(READ "${_f}" _c)

string(FIND "${_c}" "${_mark}" _at)
if(NOT _at EQUAL -1)
    return()
endif()

# 1. Swap heaps when the whole write would not fit.
set(_old1 "    /* Descriptor overflow, acquire new heaps */
    if (commandBuffer->gpuDescriptorHeaps[heapType]->currentDescriptorIndex >= commandBuffer->gpuDescriptorHeaps[heapType]->maxDescriptors) {")
set(_new1 "    /* Descriptor overflow, acquire new heaps */
    /* ${_mark}: swap when the whole write would not fit, not only when the
     * heap is already full; otherwise the copies run past its end. */
    if (commandBuffer->gpuDescriptorHeaps[heapType]->currentDescriptorIndex + resourceHandleCount > commandBuffer->gpuDescriptorHeaps[heapType]->maxDescriptors) {")

# 2. Make room for the whole draw before writing any of its tables.
set(_old2 "    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandles[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    D3D12_GPU_DESCRIPTOR_HANDLE gpuDescriptorHandle;
    D3D12_VERTEX_BUFFER_VIEW vertexBufferViews[MAX_VERTEX_BUFFERS];
")
set(_new2 "${_old2}
    /* ${_mark}: make room for every table this draw writes before writing
     * any. A swap in the middle would leave the tables already set pointing
     * into heaps that are no longer bound, so after a swap all are written
     * again into the fresh heaps. */
    {
        Uint32 viewNeed = 0;
        Uint32 samplerNeed = 0;
        D3D12DescriptorHeap *viewHeap;
        D3D12DescriptorHeap *samplerHeap;

        if (commandBuffer->needVertexSamplerBind) {
            samplerNeed += graphicsPipeline->header.num_vertex_samplers;
            viewNeed += graphicsPipeline->header.num_vertex_samplers;
        }
        if (commandBuffer->needVertexStorageTextureBind) {
            viewNeed += graphicsPipeline->header.num_vertex_storage_textures;
        }
        if (commandBuffer->needVertexStorageBufferBind) {
            viewNeed += graphicsPipeline->header.num_vertex_storage_buffers;
        }
        if (commandBuffer->needFragmentSamplerBind) {
            samplerNeed += graphicsPipeline->header.num_fragment_samplers;
            viewNeed += graphicsPipeline->header.num_fragment_samplers;
        }
        if (commandBuffer->needFragmentStorageTextureBind) {
            viewNeed += graphicsPipeline->header.num_fragment_storage_textures;
        }
        if (commandBuffer->needFragmentStorageBufferBind) {
            viewNeed += graphicsPipeline->header.num_fragment_storage_buffers;
        }

        viewHeap = commandBuffer->gpuDescriptorHeaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV];
        samplerHeap = commandBuffer->gpuDescriptorHeaps[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER];
        if (viewHeap->currentDescriptorIndex + viewNeed > viewHeap->maxDescriptors ||
            samplerHeap->currentDescriptorIndex + samplerNeed > samplerHeap->maxDescriptors) {
            D3D12_INTERNAL_SetGPUDescriptorHeaps(commandBuffer);
            commandBuffer->needVertexSamplerBind = true;
            commandBuffer->needVertexStorageTextureBind = true;
            commandBuffer->needVertexStorageBufferBind = true;
            commandBuffer->needFragmentSamplerBind = true;
            commandBuffer->needFragmentStorageTextureBind = true;
            commandBuffer->needFragmentStorageBufferBind = true;
        }
    }
")

foreach(_n 1 2)
    string(FIND "${_c}" "${_old${_n}}" _first)
    string(FIND "${_c}" "${_old${_n}}" _last REVERSE)
    if(_first EQUAL -1 OR NOT _first EQUAL _last)
        message(FATAL_ERROR "SDL patch sdl3_d3d12_descriptor_overflow part ${_n} "
                            "no longer matches ${_f} exactly once -- the SDL pin "
                            "changed; check D3D12_INTERNAL_WriteGPUDescriptors and "
                            "D3D12_INTERNAL_BindGraphicsResources and update this "
                            "patch (or drop it if SDL fixed the overflow).")
    endif()
    string(REPLACE "${_old${_n}}" "${_new${_n}}" _c "${_c}")
endforeach()

file(WRITE "${_f}" "${_c}")
message(STATUS "SDL3: patched the Direct3D 12 descriptor heap overflow")
