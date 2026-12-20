/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_test
 * Filename:      webgpu_test.h
 * Purpose:
 *   The SDL GPU test scenes (tests/sdl_gpu_web) drawn
 *   through the WebGPU layer, only in a page opened with
 *   ?gpu1=<what> (see webgpu_test.c). Without it nothing
 *   here makes a device or draws.
 *********************************************************/

#ifndef WEBGPU_TEST_H
#define WEBGPU_TEST_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* True while a test picture is on the page's WebGPU canvas. */
bool webGpuTestShowing(void);

/* Once a frame: reads the page's parameter the first time, then runs the
   test. */
void webGpuTestFrame(void);

#ifdef __cplusplus
}
#endif

#endif /* WEBGPU_TEST_H */
