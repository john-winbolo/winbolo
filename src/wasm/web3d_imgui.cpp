/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          web3d_imgui
 * Filename:      web3d_imgui.cpp
 * Purpose:
 *   What the web client's 3D view (web3d.c) draws with
 *   ImGui over its picture: the bar of how far its
 *   preparation has got and the marks over the picture,
 *   both drawn by the desktop's code (sdl3imgui.cpp), and
 *   the view's outlines and labels. Drawn
 *   on the background list at the start of each interface
 *   frame, so every window and menu stays over them.
 *********************************************************/

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h" /* ImGuiContextHook */

extern "C" {
#include "web3d.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
}

static bool s_hooked;

/* Drawn by the desktop's code, which the web build compiles for them
   (sdl3imgui.cpp): the preparation's slim bar and the marks over the
   picture (the armour bar, the arrows, the builder's marker and the bars
   over pillboxes and bases). */
extern "C" void sdl3ImguiView3dPrepBarDraw(void *drawList, float alpha, int step,
                                           float progress, float left, float right,
                                           float top);
extern "C" void sdl3ImguiView3dMarksDraw(void *drawList, ClientSim *cs,
                                         const Scene3dView *view, float rx, float ry,
                                         float rw, float rh, float picScale);

static void shadowedText(ImDrawList *dl, float cx, float cy, ImU32 colour, const char *text) {
  ImVec2 size = ImGui::CalcTextSize(text);
  ImVec2 pos(SDL_floorf(cx - size.x * 0.5f), SDL_floorf(cy - size.y * 0.5f));
  dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 220), text);
  dl->AddText(pos, colour, text);
}

/* The outlines and labels the desktop draws over its 3D picture
   (sdl3imgui.cpp), from the view's own figures, which are in the picture's
   pixels: scaled here to the interface's. */
static void drawOverlays(ImDrawList *dl) {
  SDL_FRect r;
  float kx = 1.0f, ky = 1.0f;
  bool hover = false;
  Scene3dView *view = web3dOverlayView(&r, &kx, &ky, &hover);
  if (view == NULL) return;
  dl->PushClipRect(ImVec2(r.x, r.y), ImVec2(r.x + r.w, r.y + r.h), true);
  float corners[8];
  if (hover && scene3dViewHoverOutline(view, corners)) {
    ImVec2 pts[4];
    for (int i = 0; i < 4; i++) {
      pts[i] = ImVec2(r.x + corners[i * 2] * kx, r.y + corners[i * 2 + 1] * ky);
    }
    dl->AddPolyline(pts, 4, IM_COL32(255, 255, 255, 110), ImDrawFlags_Closed, 1.5f);
  }
  float arms[16];
  if (scene3dViewGunsightOutline(view, arms)) {
    for (int i = 0; i < 4; i++) {
      dl->AddLine(ImVec2(r.x + arms[i * 4] * kx, r.y + arms[i * 4 + 1] * ky),
                  ImVec2(r.x + arms[i * 4 + 2] * kx, r.y + arms[i * 4 + 3] * ky),
                  IM_COL32(255, 255, 255, 120), 1.5f);
    }
  }
  /* The next frame's labels laid out for this font, in the picture's
     pixels; the panels lie outside the view's place here, so nothing in it
     is to be kept clear. */
  ImVec2 sample = ImGui::CalcTextSize("Mn0e");
  scene3dViewSetLabelMetrics(view, sample.x * 0.25f / kx, sample.y / ky);
  scene3dViewSetLabelAvoid(view, NULL, 0);
  int count = scene3dViewLabelCount(view);
  const Scene3dViewLabel *labels = scene3dViewLabels(view);
  for (int i = 0; i < count; i++) {
    const Scene3dViewLabel *l = &labels[i];
    if (!l->moved) continue;
    ImVec2 a(r.x + l->lineX0 * kx, r.y + l->lineY0 * ky);
    ImVec2 b(r.x + l->lineX1 * kx, r.y + l->lineY1 * ky);
    dl->AddLine(a, b, IM_COL32(0, 0, 0, 150), 2.5f);
    dl->AddLine(a, b,
                l->kind == SCENE3D_LABEL_TANK ? IM_COL32(255, 255, 255, 200)
                                              : IM_COL32(255, 240, 150, 200),
                1.0f);
  }
  for (int i = 0; i < count; i++) {
    const Scene3dViewLabel *l = &labels[i];
    float x = r.x + l->x * kx, y = r.y + l->y * ky;
    ImU32 colour = l->kind == SCENE3D_LABEL_TANK ? IM_COL32(255, 255, 255, 255)
                                                 : IM_COL32(255, 240, 150, 255);
    if (l->kind != SCENE3D_LABEL_TANK) {
      ImVec2 size = ImGui::CalcTextSize(l->text);
      float halfW = SDL_floorf(size.x * 0.5f) + 3.0f;
      float halfH = SDL_floorf(size.y * 0.5f);
      dl->AddRectFilled(ImVec2(x - halfW, y - halfH), ImVec2(x + halfW, y + halfH),
                        IM_COL32(12, 16, 22, 170), 3.0f);
    }
    shadowedText(dl, x, y, colour, l->text);
  }
  dl->PopClipRect();
  sdl3ImguiView3dMarksDraw(dl, web3dOverlaySim(), view, r.x, r.y, r.w, r.h, kx);
}

static void frameBegun(ImGuiContext *ctx, ImGuiContextHook *hook) {
  (void)ctx;
  (void)hook;
  ImDrawList *dl = ImGui::GetBackgroundDrawList();
  drawOverlays(dl);
  float alpha = 1.0f, progress = 0.0f;
  int step = 0;
  SDL_FRect place;
  if (web3dBar(&alpha, &step, &progress, &place)) {
    sdl3ImguiView3dPrepBarDraw(dl, alpha, step, progress, place.x, place.x + place.w, place.y);
  }
}

extern "C" void web3dImguiFrame(void) {
  if (s_hooked) return;
  ImGuiContext *ctx = ImGui::GetCurrentContext();
  if (ctx == NULL) return;
  ImGuiContextHook hook;
  hook.Type = ImGuiContextHookType_NewFramePost;
  hook.Callback = frameBegun;
  ImGui::AddContextHook(ctx, &hook);
  s_hooked = true;
}

extern "C" bool web3dImguiWantsMouse(void) {
  ImGuiContext *ctx = ImGui::GetCurrentContext();
  return ctx != NULL && ImGui::GetIO().WantCaptureMouse;
}
