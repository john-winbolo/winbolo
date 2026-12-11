/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * imgui_mute_widgets.h - the small widgets the blocked-players settings tab
 * and the players panel's row actions share: an on/off switch, the
 * "unverified name" tag, and the two button colours (red for Block, amber
 * for a mute that is on). Header only, so no build list has to name it.
 */

#ifndef IMGUI_MUTE_WIDGETS_H
#define IMGUI_MUTE_WIDGETS_H

#include "imgui.h"

/* Red, for Block and Unblock. */
static inline void imguiPushDangerButton(void) {
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.55f, 0.18f, 0.18f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.24f, 0.24f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.78f, 0.28f, 0.28f, 1.0f));
}

/* Amber, for a mute button whose mute is on: the button that undoes it
 * stands out from the ones that would add one. */
static inline void imguiPushMuteOnButton(void) {
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.72f, 0.45f, 0.12f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.82f, 0.53f, 0.16f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.90f, 0.60f, 0.20f, 1.0f));
}

static inline void imguiPopButtonColours(void) {
    ImGui::PopStyleColor(3);
}

/* An on/off switch: a pill with a knob, accent-filled when on. One frame
 * tall and two frames wide, so it lines up with a button beside it. It is an
 * ordinary item, so a controller can reach it and press it. Returns true on
 * the frame it is flipped. */
static inline bool imguiSwitch(const char *id, bool *on) {
    const float h = ImGui::GetFrameHeight();
    const float w = h * 1.8f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h),
                                          ImGuiButtonFlags_EnableNav);
    if (pressed) *on = !*on;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float pad = h * 0.14f;
    const float r = h * 0.5f - pad;
    const ImU32 track = *on
        ? ImGui::GetColorU32(hovered ? ImGuiCol_ButtonHovered : ImGuiCol_CheckMark)
        : ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    dl->AddRectFilled(ImVec2(p.x, p.y + pad * 0.5f),
                      ImVec2(p.x + w, p.y + h - pad * 0.5f), track,
                      (h - pad) * 0.5f);
    const float kx = *on ? p.x + w - pad - r : p.x + pad + r;
    dl->AddCircleFilled(ImVec2(kx, p.y + h * 0.5f), r,
                        IM_COL32(240, 240, 240, 255), 24);
    return pressed;
}

/* The amber "unverified name" tag: the text in a rounded box, one text line
 * tall, placed at the cursor as an ordinary item so SameLine works after
 * it. */
static inline void imguiUnverifiedTag(const char *text) {
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float padX = ImGui::GetFontSize() * 0.4f;
    const float padY = ImGui::GetFontSize() * 0.1f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 size(ts.x + padX * 2.0f, ts.y + padY * 2.0f);
    ImGui::Dummy(size);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y),
                      IM_COL32(110, 80, 20, 150), size.y * 0.5f);
    dl->AddText(ImVec2(p.x + padX, p.y + padY),
                IM_COL32(240, 190, 70, 255), text);
}

#endif /* IMGUI_MUTE_WIDGETS_H */
