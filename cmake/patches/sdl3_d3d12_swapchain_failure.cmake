# Stop SDL's Direct3D 12 GPU backend freeing its swapchain textures twice, or
# using a swapchain it no longer has, after a swapchain call fails.
#
# D3D12_INTERNAL_ResizeSwapchain in SDL 3.4.22, and in SDL main and
# release-3.4.x as of December 2026, frees the swapchain textures and then
# returns early if ResizeBuffers fails or the new textures cannot be made. The
# window data still point to the freed textures, so the next resize, or
# D3D12_INTERNAL_DestroySwapchain, frees them again: STATUS_HEAP_CORRUPTION on
# Windows. In the same way, when D3D12_INTERNAL_CreateSwapchain fails after the
# old swapchain was destroyed (a change of present mode, say), the window is
# left with freed textures and no swapchain, and later calls use both.
#
# The changes, none of them to the Xbox versions of these functions:
#  1. The textures are freed in one helper, which skips a texture that was
#     never made and clears the pointers it has freed. ResizeSwapchain and
#     DestroySwapchain (parts 1 and 2) both use it.
#  2. DestroySwapchain can be called when there is no swapchain (part 3).
#  3. CreateSwapchain leaves nothing behind when it fails. It also tests the
#     result of GetDesc1 itself, not a result left over from GetParent or
#     MakeWindowAssociation, whose failures only log a warning (parts 4, 5).
#  4. AcquireSwapchainTexture makes the swapchain again when the window has
#     none, so one failure does not lose the window for good (part 6). After a
#     failed resize needsSwapchainRecreate stays set, so the next acquire tries
#     the resize again.
#  5. SupportsSwapchainComposition does not ask a missing swapchain about its
#     colour spaces (part 7).
#
# Run with -P from the SDL source dir at configure time, after
# FetchContent_MakeAvailable(sdl3) and after sdl3_d3d12_frame_latency.cmake:
# part 4 closes the handle that patch keeps on the window data. Idempotent: an
# already-patched file is left alone. Fails if the file has neither form (the
# SDL pin moved: look again).
set(_f "src/gpu/d3d12/SDL_gpu_d3d12.c")
set(_mark "WinBolo patch sdl3_d3d12_swapchain_failure")
file(READ "${_f}" _c)

string(FIND "${_c}" "${_mark}" _at)
if(NOT _at EQUAL -1)
    return()
endif()

string(FIND "${_c}" "frameLatencyWaitable" _at)
if(_at EQUAL -1)
    message(FATAL_ERROR "SDL patch sdl3_d3d12_swapchain_failure: ${_f} does not "
                        "have the sdl3_d3d12_frame_latency patch, which must be "
                        "applied first.")
endif()

# The loop that ResizeSwapchain and DestroySwapchain each have a copy of.
set(_loop "    // Release views and clean up
    for (Uint32 i = 0; i < windowData->swapchainTextureCount; i += 1) {
        D3D12_INTERNAL_ReleaseStagingDescriptorHandle(
            &windowData->textureContainers[i].activeTexture->srvHandle);
        D3D12_INTERNAL_ReleaseStagingDescriptorHandle(
            &windowData->textureContainers[i].activeTexture->subresources[0].rtvHandles[0]);

        SDL_free(windowData->textureContainers[i].activeTexture->subresources[0].rtvHandles);
        SDL_free(windowData->textureContainers[i].activeTexture->subresources);
        SDL_free(windowData->textureContainers[i].activeTexture);
        SDL_free(windowData->textureContainers[i].textures);
    }
")

# 1. The helper, and its use in ResizeSwapchain.
set(_resize "static bool D3D12_INTERNAL_ResizeSwapchain(
    D3D12Renderer *renderer,
    D3D12WindowData *windowData)
{
    // Wait so we don't release in-flight views
    D3D12_Wait((SDL_GPURenderer *)renderer);

")
set(_old1 "${_resize}${_loop}")
set(_new1 "/* ${_mark}: free the swapchain textures and clear the pointers to them, so
 * that a failure later on cannot get them freed again. */
static void D3D12_INTERNAL_ReleaseSwapchainTextures(
    D3D12WindowData *windowData)
{
    for (Uint32 i = 0; i < MAX_FRAMES_IN_FLIGHT; i += 1) {
        D3D12TextureContainer *container = &windowData->textureContainers[i];

        if (container->activeTexture == NULL) {
            continue;
        }

        D3D12_INTERNAL_ReleaseStagingDescriptorHandle(
            &container->activeTexture->srvHandle);
        D3D12_INTERNAL_ReleaseStagingDescriptorHandle(
            &container->activeTexture->subresources[0].rtvHandles[0]);

        SDL_free(container->activeTexture->subresources[0].rtvHandles);
        SDL_free(container->activeTexture->subresources);
        SDL_free(container->activeTexture);
        SDL_free(container->textures);
        container->activeTexture = NULL;
        container->textures = NULL;
    }
}

${_resize}    // Release views and clean up
    D3D12_INTERNAL_ReleaseSwapchainTextures(windowData); /* ${_mark} */
")

# 2. Its use in DestroySwapchain.
set(_destroy "static void D3D12_INTERNAL_DestroySwapchain(
    D3D12Renderer *renderer,
    D3D12WindowData *windowData)
{
")
set(_old2 "${_destroy}${_loop}")
set(_new2 "${_destroy}    // Release views and clean up
    D3D12_INTERNAL_ReleaseSwapchainTextures(windowData); /* ${_mark} */
")

# 3. DestroySwapchain when there is no swapchain.
set(_old3 "    IDXGISwapChain_Release(windowData->swapchain);
    windowData->swapchain = NULL;
}")
set(_new3 "    /* ${_mark}: NULL when the last attempt to make one failed. */
    if (windowData->swapchain != NULL) {
        IDXGISwapChain_Release(windowData->swapchain);
        windowData->swapchain = NULL;
    }
}")

# 4. CreateSwapchain tests GetDesc1's own result, and lets go of the new
#    swapchain if it failed.
set(_old4 "    IDXGISwapChain3_GetDesc1(swapchain3, &swapchainDesc);
    CHECK_D3D12_ERROR_AND_RETURN(\"Failed to retrieve swapchain descriptor!\", false);
")
set(_new4 "    /* ${_mark}: test this call's own result, and on failure leave no
     * swapchain holding the window. */
    res = IDXGISwapChain3_GetDesc1(swapchain3, &swapchainDesc);
    if (FAILED(res)) {
        D3D12_INTERNAL_SetError(renderer, \"Failed to retrieve swapchain descriptor!\", res);
        if (windowData->frameLatencyWaitable != NULL) {
            CloseHandle(windowData->frameLatencyWaitable);
            windowData->frameLatencyWaitable = NULL;
        }
        IDXGISwapChain3_Release(swapchain3);
        return false;
    }
")

# 5. CreateSwapchain when a texture cannot be made.
set(_old5 "                &windowData->textureContainers[i])) {
            IDXGISwapChain3_Release(swapchain3);
            return false;
")
set(_new5 "                &windowData->textureContainers[i])) {
            /* ${_mark}: also frees the textures made so far and clears
             * windowData->swapchain. */
            D3D12_INTERNAL_DestroySwapchain(renderer, windowData);
            return false;
")

# 6. Make the swapchain again if the window has none.
set(_old6 "    if (windowData->needsSwapchainRecreate) {
        if (!D3D12_INTERNAL_ResizeSwapchain(renderer, windowData)) {")
set(_new6 "#if !(defined(SDL_PLATFORM_XBOXONE) || defined(SDL_PLATFORM_XBOXSERIES))
    /* ${_mark}: an earlier failure left the window without a swapchain. */
    if (windowData->swapchain == NULL) {
        if (!D3D12_INTERNAL_CreateSwapchain(
                renderer,
                windowData,
                windowData->swapchainComposition,
                windowData->present_mode)) {
            return false;
        }
        windowData->needsSwapchainRecreate = false;
    }
#endif

${_old6}")

# 7. No swapchain, so no colour space to ask about.
set(_old7 "    if (swapchainComposition != SDL_GPU_SWAPCHAINCOMPOSITION_SDR) {
        IDXGISwapChain3_CheckColorSpaceSupport(")
set(_new7 "    if (swapchainComposition != SDL_GPU_SWAPCHAINCOMPOSITION_SDR) {
        /* ${_mark} */
        if (windowData->swapchain == NULL) {
            return false;
        }

        IDXGISwapChain3_CheckColorSpaceSupport(")

foreach(_n 1 2 3 4 5 6 7)
    string(FIND "${_c}" "${_old${_n}}" _first)
    string(FIND "${_c}" "${_old${_n}}" _last REVERSE)
    if(_first EQUAL -1 OR NOT _first EQUAL _last)
        message(FATAL_ERROR "SDL patch sdl3_d3d12_swapchain_failure part ${_n} "
                            "no longer matches ${_f} exactly once -- the SDL pin "
                            "changed; check D3D12_INTERNAL_ResizeSwapchain, "
                            "D3D12_INTERNAL_DestroySwapchain, "
                            "D3D12_INTERNAL_CreateSwapchain, "
                            "D3D12_INTERNAL_AcquireSwapchainTexture and "
                            "D3D12_SupportsSwapchainComposition, and update this "
                            "patch (or drop it if SDL fixed the double free).")
    endif()
    string(REPLACE "${_old${_n}}" "${_new${_n}}" _c "${_c}")
endforeach()

file(WRITE "${_f}" "${_c}")
message(STATUS "SDL3: patched the Direct3D 12 swapchain failure handling")
