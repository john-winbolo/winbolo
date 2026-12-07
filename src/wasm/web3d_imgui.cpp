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
 *   preparation has got, as the desktop draws it
 *   (sdl3imgui.cpp, which the web build compiles without
 *   the 3D view), and the view's outlines and labels. Drawn
 *   on the background list at the start of each interface
 *   frame, so every window and menu stays over them.
 *********************************************************/

#include <SDL3/SDL.h>
#include <float.h>

#include "imgui.h"
#include "imgui_internal.h" /* ImGuiContextHook */

extern "C" {
#include "web3d.h"
#include "../gui/lang.h"
#include "../gui/sdl3/scene3d/scene3d_prep.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
}
#include "../gui/sdl3/dialogs/imgui_dialog_utils.h"

static bool s_hooked;

static const char *stepText(int step) {
  switch (step) {
  case SCENE3D_PREP_PIPELINES: return langGetText(STR_VIEW3D_PREP_PIPELINES);
  case SCENE3D_PREP_MODELS:    return langGetText(STR_VIEW3D_PREP_MODELS);
  case SCENE3D_PREP_IMAGES:    return langGetText(STR_VIEW3D_PREP_IMAGES);
  case SCENE3D_PREP_GROUND:    return langGetText(STR_VIEW3D_PREP_GROUND);
  default:                     return "";
  }
}

/* A colour of the theme at alpha times its own. */
static ImU32 themeColour(ImGuiCol which, float alpha) {
  ImVec4 c = ImGui::GetStyle().Colors[which];
  c.w *= alpha;
  return ImGui::ColorConvertFloat4ToU32(c);
}

/* The desktop's slim bar (view3dPrepBarDraw), across the top middle of the
   view's place. */
static void drawBar(ImDrawList *dl, float alpha, int step, float progress,
                    const SDL_FRect &place) {
  ImGuiIO &io = ImGui::GetIO();
  if (io.DisplaySize.x < 1.0f || io.DisplaySize.y < 1.0f) return;
  const float left = place.x, right = place.x + place.w, top = place.y;
  const float s = dialogComputeScale((int)io.DisplaySize.x, (int)io.DisplaySize.y);
  ImFont *face = ImGui::GetFont();
  const float font = ImGui::GetFontSize();
  const char *title = langGetText(STR_VIEW3D_PREP_TITLE);
  const char *what = stepText(step);
  const ImVec2 titleExt = face->CalcTextSizeA(font, FLT_MAX, 0.0f, title);
  const ImVec2 whatExt = face->CalcTextSizeA(font, FLT_MAX, 0.0f, what);
  const float pad = SDL_floorf(8.0f * s);
  const float gap = SDL_floorf(14.0f * s);
  const float margin = SDL_floorf(8.0f * s);
  const float barH = SDL_max(3.0f, SDL_floorf(4.0f * s));
  const float lineGap = SDL_floorf(5.0f * s);
  float width = titleExt.x + gap + whatExt.x + pad * 2.0f;
  width = SDL_max(width, 280.0f * s);
  width = SDL_min(width, 520.0f * s);
  width = SDL_min(width, right - left - margin * 2.0f);
  if (width < 40.0f) return;
  width = SDL_ceilf(width);
  const bool twoLines = titleExt.x + gap + whatExt.x + pad * 2.0f > width;
  const float textH = twoLines ? titleExt.y + whatExt.y : SDL_max(titleExt.y, whatExt.y);
  const float height = pad + textH + lineGap + barH + pad;
  const ImVec2 p0(SDL_floorf((left + right - width) * 0.5f), SDL_floorf(top + margin));
  const ImVec2 p1(p0.x + width, p0.y + height);
  const float round = SDL_floorf(5.0f * s);
  dl->AddRectFilled(p0, p1, themeColour(ImGuiCol_WindowBg, 0.9f * alpha), round);
  dl->AddRect(p0, p1, themeColour(ImGuiCol_Border, alpha), round);
  dl->PushClipRect(ImVec2(p0.x + pad, p0.y), ImVec2(p1.x - pad, p1.y), true);
  const float y = p0.y + pad;
  dl->AddText(face, font, ImVec2(p0.x + pad, y), themeColour(ImGuiCol_Text, alpha), title);
  const ImVec2 whatAt = twoLines ? ImVec2(p0.x + pad, y + titleExt.y)
                                 : ImVec2(p0.x + pad + titleExt.x + gap, y);
  dl->AddText(face, font, whatAt, themeColour(ImGuiCol_Text, 0.62f * alpha), what);
  dl->PopClipRect();
  const ImVec2 b0(p0.x + pad, y + textH + lineGap);
  const ImVec2 b1(p1.x - pad, b0.y + barH);
  const float barRound = barH * 0.5f;
  dl->AddRectFilled(b0, b1, themeColour(ImGuiCol_FrameBg, alpha), barRound);
  if (progress < 0.0f) progress = 0.0f;
  if (progress > 1.0f) progress = 1.0f;
  const float fillW = SDL_floorf((b1.x - b0.x) * progress);
  if (fillW >= 1.0f) {
    dl->AddRectFilled(b0, ImVec2(b0.x + SDL_max(fillW, barH), b1.y),
                      themeColour(ImGuiCol_CheckMark, alpha), barRound);
  }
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
}

static void frameBegun(ImGuiContext *ctx, ImGuiContextHook *hook) {
  (void)ctx;
  (void)hook;
  ImDrawList *dl = ImGui::GetBackgroundDrawList();
  drawOverlays(dl);
  float alpha = 1.0f, progress = 0.0f;
  int step = 0;
  SDL_FRect place;
  if (web3dBar(&alpha, &step, &progress, &place)) drawBar(dl, alpha, step, progress, place);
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
