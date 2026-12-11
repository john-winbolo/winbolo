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
 *   the view's outlines and labels, kept clear of the full
 *   screen map's panels where the picture fills its frame.
 *   Drawn on the background list at the start of each interface
 *   frame, so every window and menu stays over them.
 *********************************************************/

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h" /* ImGuiContextHook */

extern "C" {
#include "web3d.h"
#include "../gui/sdl3/overview_hud_layout.h"
#include "../gui/sdl3/sdl3draw.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
}

/* The interface frame drawn over: each ImGui context the page makes (the
   welcome dialog's, then one for each game) takes the hook afresh. */
static ImGuiContext *s_hookedContext;

/* Drawn by the desktop's code, which the web build compiles for them
   (sdl3imgui.cpp): the preparation's slim bar and the marks over the
   picture (the armour bar, the arrows, the builder's marker and the bars
   over pillboxes and bases). */
extern "C" void sdl3ImguiView3dPrepBarDraw(void *drawList, float alpha, int step,
                                           float progress, float left, float right,
                                           float top);
extern "C" void sdl3ImguiView3dMarksDraw(void *drawList, ClientSim *cs,
                                         const Scene3dView *view, float rx, float ry,
                                         float rw, float rh, float picScale,
                                         const float *clearArea, const float (*panels)[4],
                                         int panelCount);
/* Whether the pointer is on the picture where it fills the full screen
   map's frame, off the frame's panels (sdl3imgui.cpp). */
extern "C" bool sdl3ImguiFramePointerOnScene(void);

#define WEB3D_PANELS 3

/* In the full screen map's frame the picture lies under the frame's panels
   (the build strip on the left, the status column on the right, the
   newswire along the bottom): their rects, as left, top, right and bottom
   from the picture's corner in the interface's units, into panels, and the
   part they leave clear into clear. Returns the number of panels, 0 in the
   classic view's place, where the panels lie outside the picture. */
static int framePanels(const SDL_FRect *r, float panels[WEB3D_PANELS][4], float clear[4]) {
  clear[0] = 0.0f;
  clear[1] = 0.0f;
  clear[2] = r->w;
  clear[3] = r->h;
  OverviewHudLayout hud;
  float fx = 0.0f, fy = 0.0f, fw = 0.0f, fh = 0.0f;
  if (!sdl3DrawIsOverviewInWindow() || !sdl3DrawGetOverviewInWindowRect(&fx, &fy, &fw, &fh) ||
      fx != r->x || fy != r->y || !sdl3DrawGetOverviewHudLayout(&hud)) {
    return 0;
  }
  float *b = panels[0], *c = panels[1], *n = panels[2];
  b[0] = hud.buildX;    b[1] = hud.buildY;    b[2] = hud.buildX + hud.buildW;
  b[3] = hud.buildY + hud.buildH;
  c[0] = hud.columnX;   c[1] = hud.columnY;   c[2] = hud.columnX + hud.columnW;
  c[3] = hud.columnY + hud.columnH;
  n[0] = hud.newswireX; n[1] = hud.newswireY; n[2] = hud.newswireX + hud.newswireW;
  n[3] = hud.newswireY + hud.newswireH;
  if (hud.buildW > 0.0f) clear[0] = hud.buildX + hud.buildW;
  if (hud.columnW > 0.0f && hud.columnX > clear[0]) clear[2] = hud.columnX;
  if (hud.newswireH > 0.0f && hud.newswireY > 0.0f) clear[3] = hud.newswireY;
  return WEB3D_PANELS;
}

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
  float panels[WEB3D_PANELS][4], clear[4];
  int panelCount = framePanels(&r, panels, clear);
  /* The panels in the interface's units, for the marks drawn below; the
     labels take them in the picture's pixels. */
  float panelsShown[WEB3D_PANELS][4];
  SDL_memcpy(panelsShown, panels, sizeof panelsShown);
  /* The outlines and labels stay off the panels. */
  dl->PushClipRect(ImVec2(r.x + clear[0], r.y + clear[1]), ImVec2(r.x + clear[2], r.y + clear[3]),
                   true);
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
     pixels, kept clear of the frame's panels where the picture lies under
     them. */
  for (int i = 0; i < panelCount; i++) {
    panels[i][0] /= kx;
    panels[i][1] /= ky;
    panels[i][2] /= kx;
    panels[i][3] /= ky;
  }
  ImVec2 sample = ImGui::CalcTextSize("Mn0e");
  scene3dViewSetLabelMetrics(view, sample.x * 0.25f / kx, sample.y / ky);
  scene3dViewSetLabelAvoid(view, panelCount > 0 ? (const float(*)[4])panels : NULL, panelCount);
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
  sdl3ImguiView3dMarksDraw(dl, web3dOverlaySim(), view, r.x, r.y, r.w, r.h, kx,
                           panelCount > 0 ? clear : NULL,
                           panelCount > 0 ? (const float(*)[4])panelsShown : NULL, panelCount);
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

/* Whether ctx already has the hook: a context made at the address of one
   that was destroyed is a new one, without it. */
static bool hookedIn(ImGuiContext *ctx) {
  for (int i = 0; i < ctx->Hooks.Size; i++) {
    if (ctx->Hooks[i].Callback == frameBegun) return true;
  }
  return false;
}

extern "C" void web3dImguiFrame(void) {
  ImGuiContext *ctx = ImGui::GetCurrentContext();
  if (ctx == NULL) return;
  if (ctx == s_hookedContext && hookedIn(ctx)) return;
  if (!hookedIn(ctx)) {
    ImGuiContextHook hook;
    hook.Type = ImGuiContextHookType_NewFramePost;
    hook.Callback = frameBegun;
    ImGui::AddContextHook(ctx, &hook);
  }
  s_hookedContext = ctx;
}

extern "C" bool web3dImguiWantsMouse(void) {
  ImGuiContext *ctx = ImGui::GetCurrentContext();
  /* The full screen map's frame is a window over the whole picture, and
     the pointer on it off its panels is the picture's. */
  return ctx != NULL && ImGui::GetIO().WantCaptureMouse && !sdl3ImguiFramePointerOnScene();
}
