/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          shadertest_wasm
 * Filename:      shadertest_wasm.c
 * Purpose:
 *   Hands the 3D view's shaders, as GLSL ES 3.00 source, to
 *   the page's shader test (js/webshader.js), which the page
 *   runs only when opened with ?shadertest=1. The test
 *   compiles them in a WebGL2 context of its own; nothing
 *   here draws, and nothing in the game calls these.
 *********************************************************/

#include <emscripten.h>

#include "../gui/sdl3/scene3d/scene3d_shaders_gles.inc"

/* The number of shaders. */
EMSCRIPTEN_KEEPALIVE
int wbWasmShaderTestCount(void) {
  return (int)(sizeof kScene3dGlesSources / sizeof kScene3dGlesSources[0]);
}

/* Shader index's name (kScene3dVert and so on), or NULL past the end. */
EMSCRIPTEN_KEEPALIVE
const char *wbWasmShaderTestName(int index) {
  if (index < 0 || index >= wbWasmShaderTestCount()) {
    return NULL;
  }
  return kScene3dGlesNames[index];
}

/* Shader index's stage, "vertex" or "fragment", or NULL past the end. */
EMSCRIPTEN_KEEPALIVE
const char *wbWasmShaderTestStage(int index) {
  if (index < 0 || index >= wbWasmShaderTestCount()) {
    return NULL;
  }
  return kScene3dGlesStages[index];
}

/* Shader index's source, or NULL past the end. */
EMSCRIPTEN_KEEPALIVE
const char *wbWasmShaderTestSource(int index) {
  if (index < 0 || index >= wbWasmShaderTestCount()) {
    return NULL;
  }
  return kScene3dGlesSources[index];
}
