/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "dialog_footer.h"
#include "imgui_dialog_utils.h"

#include <algorithm>

namespace WBUI {

/* Cancel button palette — muted slate, low contrast against the dark
 * theme so the eye lands on the primary (Confirm) action first.
 * Hardcoded here for the initial pass; can be promoted to wb_theme
 * if a Light theme later needs to override. */
static const ImVec4 kCancelBg       = ImVec4(0.25f, 0.25f, 0.28f, 1.0f);
static const ImVec4 kCancelHovered  = ImVec4(0.35f, 0.35f, 0.38f, 1.0f);
static const ImVec4 kCancelActive   = ImVec4(0.20f, 0.20f, 0.22f, 1.0f);

/* Minimum button width so a one-character label like "OK" doesn't
 * collapse to a tiny square inside the centered cluster. */
static const float kMinButtonWidth = 90.0f;

void PushCancelStyle() {
    ImGui::PushStyleColor(ImGuiCol_Button,        kCancelBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kCancelHovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  kCancelActive);
}

void PopCancelStyle() {
    ImGui::PopStyleColor(3);
}

bool DrawPanelCloseX() {
    /* Sized off the font so it scales with the dialog. Roughly the
     * height of one line of text, square. */
    float sz = ImGui::GetFontSize() * 1.4f;
    float pad = ImGui::GetStyle().WindowPadding.x;

    /* Anchor top-right of the window. GetWindowPos is the window's
     * top-left in screen space. */
    ImVec2 winPos  = ImGui::GetWindowPos();
    ImVec2 winSize = ImGui::GetWindowSize();
    ImVec2 btnPos  = ImVec2(winPos.x + winSize.x - sz - pad,
                            winPos.y + pad);

    /* Anchor an invisible button at top-right via cursor positioning,
     * relative to window content area. We save/restore the cursor so
     * subsequent widgets in the body draw normally. */
    ImVec2 savedCursor = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(winSize.x - sz - pad, pad));

    ImGui::PushID("##wb_panel_close_x");
    /* Keep the close X out of keyboard nav — otherwise on first frame
     * ImGui auto-focuses the first nav widget, which would be this X,
     * and Enter could activate it instead of going to the panel's
     * intended input field. */
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
    /* Transparent button — we'll draw the X glyph ourselves so we can
     * control its color/weight independently of the button background. */
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.35f, 0.35f, 0.38f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.20f, 0.20f, 0.22f, 1.0f));
    bool clicked = ImGui::Button("##close", ImVec2(sz, sz));
    bool hovered = ImGui::IsItemHovered();
    ImGui::PopStyleColor(3);
    ImGui::PopItemFlag();
    ImGui::PopID();

    /* Draw the X glyph on top of the button. Brighter on hover so the
     * affordance is obvious; muted otherwise to read as secondary. */
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImU32 col = hovered ? IM_COL32(230, 230, 235, 255)
                        : IM_COL32(170, 170, 180, 255);
    float inset = sz * 0.28f;
    ImVec2 a = ImVec2(btnPos.x + inset,        btnPos.y + inset);
    ImVec2 b = ImVec2(btnPos.x + sz - inset,   btnPos.y + sz - inset);
    ImVec2 c = ImVec2(btnPos.x + sz - inset,   btnPos.y + inset);
    ImVec2 d = ImVec2(btnPos.x + inset,        btnPos.y + sz - inset);
    dl->AddLine(a, b, col, 1.5f, ImDrawFlags_StrokeLegacy);
    dl->AddLine(c, d, col, 1.5f, ImDrawFlags_StrokeLegacy);

    ImGui::SetCursorPos(savedCursor);
    return clicked;
}

/* Gate on IsWindowFocused(RootAndChildWindows) rather than IsPopupOpen.
 *
 * IsPopupOpen("") would have matched ANY popup — including the popup
 * whose body is currently calling us — so the helper would self-disable
 * inside nested popups (the SetPlayerName Enter/Esc bug in the Game
 * Browser). IsWindowFocused is the correct frame of reference: a popup
 * body sees its own window as focused (returns true → keys fire), while
 * a parent panel whose child popup is on top sees the popup as focused,
 * not itself (returns false → no spurious cancel underneath the popup).
 *
 * RootAndChildWindows so a popup with its own sub-child windows still
 * registers as focused from the outermost popup body. */
bool CancelKeyPressed() {
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return false;
    /* Escape inside a child window / scroll region pops out of that
       sub-region via ImGui's NavCancel rather than closing the whole
       dialog.  The SDL gamepad B-button path already yields here
       (dialogHandleGamepadCancelEvent); mirror it for the keyboard /
       Steam Input Escape path so nested-panel nav behaves the same on a
       Steam launch, where the pad is hidden from SDL and B arrives as an
       injected Escape.  Ctrl+W / Cmd+. stay explicit close shortcuts and
       still close from anywhere. */
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) && !dialogNavWasInsideSubRegionAtFrameStart()) return true;
    if (ImGui::IsKeyPressed(ImGuiKey_W) && IMGUI_PRIMARY_KEY_DOWN()) return true;
#ifdef __APPLE__
    if (ImGui::IsKeyPressed(ImGuiKey_Period) && ImGui::GetIO().KeySuper) return true;
#endif
    return false;
}

/* Same focus gate as CancelKeyPressed — Enter is the keyboard equivalent
 * of clicking the Confirm button, so it must only fire for the focused
 * window, not its background ancestors. */
static bool confirmKeyPressed() {
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return false;
    return ImGui::IsKeyPressed(ImGuiKey_Enter) ||
           ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
}

/* Compute button width that fits the widest label, with min clamp.
 * labels[] may contain NULLs (skipped). */
static float computeButtonWidth(const char *const labels[], int count) {
    float widest = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (!labels[i]) continue;
        ImVec2 sz = ImGui::CalcTextSize(labels[i]);
        if (sz.x > widest) widest = sz.x;
    }
    float padded = widest + ImGui::GetStyle().FramePadding.x * 2.0f;
    float minW = kMinButtonWidth * (ImGui::GetFontSize() / 16.0f);
    return std::max(padded, minW);
}

static void drawSeparatorAbove() {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
}

int DialogFooter(const char *cancelLabel,
                 const char *confirmLabel,
                 bool enterConfirms,
                 bool showSeparator,
                 bool confirmDisabled) {
    if (showSeparator) drawSeparatorAbove();

    int result = FOOTER_NONE;

    const char *labels[2] = { cancelLabel, confirmLabel };
    float btnW = computeButtonWidth(labels, 2);
    float spacing = ImGui::GetStyle().ItemSpacing.x;
    float availW = ImGui::GetContentRegionAvail().x;

    int btnCount = (cancelLabel ? 1 : 0) + (confirmLabel ? 1 : 0);
    float totalW = btnW * btnCount + spacing * (btnCount - 1);
    float startX = ImGui::GetCursorPosX() + (availW - totalW) * 0.5f;
    if (startX < ImGui::GetCursorPosX()) startX = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(startX);

    if (cancelLabel) {
        PushCancelStyle();
        if (ImGui::Button(cancelLabel, ImVec2(btnW, 0))) {
            result = FOOTER_CANCEL;
        }
        PopCancelStyle();
        imguiHandOnHover();
        if (confirmLabel) ImGui::SameLine(0.0f, spacing);
    }

    if (confirmLabel) {
        if (confirmDisabled) ImGui::BeginDisabled();
        if (ImGui::Button(confirmLabel, ImVec2(btnW, 0))) {
            result = FOOTER_CONFIRM;
        }
        imguiHandOnHover();
        if (confirmDisabled) ImGui::EndDisabled();
    }

    /* Key bindings. Esc/Ctrl+W/Cmd+. always cancel (even on OK-only
     * dialogs — caller treats that as dismiss). Enter confirms only
     * when the caller has indicated the dialog has a text input, and
     * suppresses when the Confirm button itself is disabled — Enter
     * is the keyboard equivalent of clicking Confirm. */
    if (result == FOOTER_NONE && CancelKeyPressed()) {
        result = FOOTER_CANCEL;
    }
    if (result == FOOTER_NONE && enterConfirms && !confirmDisabled &&
        confirmKeyPressed()) {
        result = FOOTER_CONFIRM;
    }

    return result;
}

int DialogFooter3(const char *cancelLabel,
                  const char *destructiveLabel,
                  const char *primaryLabel,
                  bool enterConfirms,
                  bool showSeparator,
                  bool primaryDisabled,
                  bool destructiveDisabled) {
    IM_ASSERT(cancelLabel && destructiveLabel && primaryLabel &&
              "DialogFooter3 requires all three labels; use DialogFooter for fewer buttons");
    if (showSeparator) drawSeparatorAbove();

    int result = FOOTER_NONE;

    const char *labels[3] = { cancelLabel, destructiveLabel, primaryLabel };
    float btnW = computeButtonWidth(labels, 3);
    float spacing = ImGui::GetStyle().ItemSpacing.x;
    float availW = ImGui::GetContentRegionAvail().x;

    float totalW = btnW * 3.0f + spacing * 2.0f;
    float startX = ImGui::GetCursorPosX() + (availW - totalW) * 0.5f;
    if (startX < ImGui::GetCursorPosX()) startX = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(startX);

    PushCancelStyle();
    if (ImGui::Button(cancelLabel, ImVec2(btnW, 0))) {
        result = FOOTER_CANCEL;
    }
    PopCancelStyle();
    imguiHandOnHover();

    ImGui::SameLine(0.0f, spacing);
    if (destructiveDisabled) ImGui::BeginDisabled();
    if (ImGui::Button(destructiveLabel, ImVec2(btnW, 0))) {
        result = FOOTER_DESTRUCTIVE;
    }
    imguiHandOnHover();
    if (destructiveDisabled) ImGui::EndDisabled();

    ImGui::SameLine(0.0f, spacing);
    if (primaryDisabled) ImGui::BeginDisabled();
    if (ImGui::Button(primaryLabel, ImVec2(btnW, 0))) {
        result = FOOTER_CONFIRM;
    }
    imguiHandOnHover();
    if (primaryDisabled) ImGui::EndDisabled();

    if (result == FOOTER_NONE && CancelKeyPressed()) {
        result = FOOTER_CANCEL;
    }
    if (result == FOOTER_NONE && enterConfirms && !primaryDisabled &&
        confirmKeyPressed()) {
        result = FOOTER_CONFIRM;
    }

    return result;
}

}  /* namespace WBUI */
