# Stop SDL's Direct3D 12 GPU backend queueing frames ahead of the display
# when vsync is on.
#
# SDL 3.4.22 creates its Direct3D 12 swapchain with no limit on how many
# presented frames may wait for the display, so DXGI's default applies: up to
# three. Present(1) returns as soon as the frame is queued, the game draws the
# next frame from input read at that moment, and that frame then waits behind
# the ones already queued. SDL's Direct3D 11 2D renderer, which the game used
# before the 3D view, sets a maximum frame latency of 1
# (IDXGIDevice1::SetMaximumFrameLatency); a Direct3D 12 device has no
# IDXGIDevice, so the limit can only be had from a swapchain made with
# DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT. Players saw the game
# answer the keys about two frames later than 2.2.2 at 60 Hz with vsync on.
#
# The change, for a swapchain in the VSYNC present mode only (the mailbox and
# immediate modes are made and presented exactly as before; SDL makes a new
# swapchain whenever the present mode changes):
#  1. The swapchain is made with the waitable-object flag, its maximum frame
#     latency is set to 1, and the handle of its waitable object is kept. The
#     flag is kept on the window data and given to ResizeBuffers, which fails
#     if that flag differs from the one the swapchain was made with.
#  2. Before each Present every signal already on the waitable object is
#     taken, and after the Present the object is waited on. DXGI signals it
#     each time a presented frame leaves the queue for the display, so the
#     wait ends when the frame just presented is shown, and the caller reads
#     input for the next frame then. Taking the old signals first means a
#     count left over from creation or from a resize cannot let a later frame
#     through early.
#     The wait is at most 50 ms, longer than a refresh at 24 Hz, so a window
#     whose frames are never shown (covered or minimised) keeps running.
#  3. A wait that ends without its frame's signal (it timed out, or was left
#     out because DXGI said the window is hidden) leaves that signal to arrive
#     later. If it arrives after the next frame's signals were taken, it ends
#     that frame's wait a frame early, and then each frame's signal ends the
#     wait of the frame after it: the game stays one frame ahead of the
#     display until a slow frame happens to put it back. Measured at 60 Hz
#     with one wait made to end early: a key reached the screen in 31 ms
#     before and 48 ms from then on. So the window data remembers that a
#     signal is owed. Taking a signal before a Present clears the debt. When
#     a wait gets a signal while one is owed, that signal may be the earlier
#     frame's, so the frame's own is waited for as well, 50 ms at most, and
#     the debt is cleared: a signal that never comes costs that one wait.
#     Two such waits in a row (a frame more than 100 ms on its way to the
#     display) are not caught.
#
# With vsync on and a frame that takes longer than one refresh to draw, the
# game now draws at half the refresh rate, as a double-buffered vsync does;
# before, the queue let it run a little ahead. The Frame rate setting's
# choices that turn vsync off are not affected.
#
# Run with -P from the SDL source dir at configure time, after
# FetchContent_MakeAvailable(sdl3). Idempotent: an already-patched file is left
# alone. Fails if the file has neither form (the SDL pin moved: look again),
# or if it was patched by the first form of this script, which had no part 3
# above: this script cannot turn that form into this one.
set(_f "src/gpu/d3d12/SDL_gpu_d3d12.c")
set(_mark "WinBolo patch sdl3_d3d12_frame_latency")
file(READ "${_f}" _c)

string(FIND "${_c}" "${_mark}" _at)
if(NOT _at EQUAL -1)
    string(FIND "${_c}" "frameLatencySignalOwed" _owed)
    if(_owed EQUAL -1)
        message(FATAL_ERROR "SDL patch sdl3_d3d12_frame_latency: ${_f} holds an "
                            "earlier form of this patch. Put the file back as "
                            "SDL has it (in the SDL source dir: git checkout -- "
                            "${_f}) and configure again; the patches are then "
                            "applied afresh.")
    endif()
    return()
endif()

# 1. The window data keeps the flags the swapchain was made with, the
#    waitable object's handle, and whether an earlier frame's signal is owed.
set(_old1 "    IDXGISwapChain3 *swapchain;
#endif
    SDL_GPUPresentMode present_mode;")
set(_new1 "    IDXGISwapChain3 *swapchain;
    /* ${_mark}: the flags the swapchain was made with, and the handle of its
     * frame latency waitable object (NULL when it has none). */
    UINT swapchainFlags;
    HANDLE frameLatencyWaitable;
    /* True while a frame presented earlier may still send its signal: the
     * wait after its Present ended without one. */
    bool frameLatencySignalOwed;
#endif
    SDL_GPUPresentMode present_mode;")

# 2. ResizeBuffers is given the flags the swapchain was made with.
set(_old2 "        DXGI_FORMAT_UNKNOWN, // Keep the old format
        renderer->supportsTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);")
set(_new2 "        DXGI_FORMAT_UNKNOWN, // Keep the old format
        windowData->swapchainFlags); /* ${_mark} */")

# 3. The waitable object's handle is closed with the swapchain.
set(_old3 "    IDXGISwapChain_Release(windowData->swapchain);
    windowData->swapchain = NULL;
}")
set(_new3 "    /* ${_mark} */
    if (windowData->frameLatencyWaitable != NULL) {
        CloseHandle(windowData->frameLatencyWaitable);
        windowData->frameLatencyWaitable = NULL;
    }

    IDXGISwapChain_Release(windowData->swapchain);
    windowData->swapchain = NULL;
}")

# 4. A swapchain in the VSYNC present mode is made with the waitable-object
#    flag.
set(_old4 "    if (renderer->supportsTearing) {
        swapchainDesc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    } else {
        swapchainDesc.Flags = 0;
    }

    if (!IsWindow(dxgiHandle)) {")
set(_new4 "    if (renderer->supportsTearing) {
        swapchainDesc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    } else {
        swapchainDesc.Flags = 0;
    }

    /* ${_mark}: with vsync, limit the frames queued for the display. */
    if (presentMode == SDL_GPU_PRESENTMODE_VSYNC) {
        swapchainDesc.Flags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    }
    windowData->swapchainFlags = swapchainDesc.Flags;
    windowData->frameLatencyWaitable = NULL;
    windowData->frameLatencySignalOwed = false;

    if (!IsWindow(dxgiHandle)) {")

# 5. Its maximum frame latency is set to 1 and the handle is kept.
set(_old5 "    CHECK_D3D12_ERROR_AND_RETURN(\"Could not create IDXGISwapChain3\", false);
")
set(_new5 "${_old5}
    /* ${_mark}: without the handle the swapchain presents as SDL made it. */
    if (presentMode == SDL_GPU_PRESENTMODE_VSYNC) {
        res = IDXGISwapChain3_SetMaximumFrameLatency(swapchain3, 1);
        if (SUCCEEDED(res)) {
            windowData->frameLatencyWaitable =
                IDXGISwapChain3_GetFrameLatencyWaitableObject(swapchain3);
        }
        if (windowData->frameLatencyWaitable == NULL) {
            SDL_LogWarn(
                SDL_LOG_CATEGORY_GPU,
                \"No frame latency waitable object; frames may queue ahead of the display\");
        }
    }
")

# 6. Present, then wait until the frame presented has left the queue.
set(_old6 "        res = IDXGISwapChain_Present(
            windowData->swapchain,
            syncInterval,
            presentFlags);
        if (FAILED(res)) {
            result = false;
        }
")
set(_new6 "        /* ${_mark}: take the signals already there, so the wait below
         * ends on a frame leaving the queue after this Present. A signal taken
         * here is the one an earlier frame owed, if any was. */
        if (windowData->frameLatencyWaitable != NULL) {
            while (WaitForSingleObjectEx(windowData->frameLatencyWaitable, 0, FALSE) == WAIT_OBJECT_0) {
                windowData->frameLatencySignalOwed = false;
            }
        }

        res = IDXGISwapChain_Present(
            windowData->swapchain,
            syncInterval,
            presentFlags);
        if (FAILED(res)) {
            result = false;
        }

        /* ${_mark}: wait until the frame presented is shown, 50 ms at most.
         * A wait that ends without this frame's signal leaves that signal to
         * arrive later, where it would end the next frame's wait a frame
         * early, and every wait after it. So remember that one is owed; when
         * a wait gets a signal while one is owed, it may be the earlier
         * frame's, and this frame's own is waited for as well. A signal that
         * never comes costs that second wait once, then the debt is cleared. */
        if (windowData->frameLatencyWaitable != NULL && SUCCEEDED(res)) {
            if (res == DXGI_STATUS_OCCLUDED) {
                windowData->frameLatencySignalOwed = true;
            } else if (WaitForSingleObjectEx(windowData->frameLatencyWaitable, 50, FALSE) != WAIT_OBJECT_0) {
                windowData->frameLatencySignalOwed = true;
            } else if (windowData->frameLatencySignalOwed) {
                WaitForSingleObjectEx(windowData->frameLatencyWaitable, 50, FALSE);
                windowData->frameLatencySignalOwed = false;
            }
        }
")

foreach(_n 1 2 3 4 5 6)
    string(FIND "${_c}" "${_old${_n}}" _first)
    string(FIND "${_c}" "${_old${_n}}" _last REVERSE)
    if(_first EQUAL -1 OR NOT _first EQUAL _last)
        message(FATAL_ERROR "SDL patch sdl3_d3d12_frame_latency part ${_n} "
                            "no longer matches ${_f} exactly once -- the SDL pin "
                            "changed; check D3D12WindowData, "
                            "D3D12_INTERNAL_ResizeSwapchain, "
                            "D3D12_INTERNAL_DestroySwapchain, "
                            "D3D12_INTERNAL_CreateSwapchain and the Present in "
                            "D3D12_Submit, and update this patch (or drop it if "
                            "SDL limits the frame latency itself).")
    endif()
    string(REPLACE "${_old${_n}}" "${_new${_n}}" _c "${_c}")
endforeach()

file(WRITE "${_f}" "${_c}")
message(STATUS "SDL3: patched the Direct3D 12 frame latency")
