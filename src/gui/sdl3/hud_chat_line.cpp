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


/*********************************************************
 * Name:          hud_chat_line.cpp
 * Purpose:       Implementation of the HUD chat line's drawing —
 *                see hud_chat_line.h.
 *********************************************************/

#include "imgui.h"
#include "imgui_internal.h"

#include "hud_chat_line.h"

static ImU32 destColour(HudChatDest dest, int alpha) {
    const HudChatColour c = hudChatDestColour(dest);
    return IM_COL32(c.r, c.g, c.b, alpha);
}

/* ImGuiInputTextFlags_CallbackCompletion says the field reads Tab itself, so
   neither ImGui nor the focus outline (imgui_nav_outline.cpp) takes the key.
   The read itself is in hudChatLineDraw, which also wants Shift+Tab. */
static int tabCallback(ImGuiInputTextCallbackData *) { return 0; }

/* The destination and its arrow; a click opens the list. Returns the width
   it took. */
static float drawDestButton(const HudChatLineIn *in, HudChatLineState *state) {
    const HudChatRect &r = in->rect;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const char *name  = in->names[in->dest];
    const float arrow = r.fontPx * 0.5f;
    const float gap   = r.pad;
    /* The count says why a message for selected players does not go. It is
       kept out of the name's clipping. */
    const char *count  = hudChatDestOffered(in->dest, in->haveSelected) ? "" : " (0)";
    const float countW = ImGui::CalcTextSize(count).x;
    float textW = ImGui::CalcTextSize(name).x;
    const float maxText = r.w * 0.45f - 2.0f * r.pad - gap - arrow - countW;
    if (textW > maxText) textW = maxText;
    if (textW < 1.0f) textW = 1.0f;
    const float w = r.pad + textW + countW + gap + arrow + r.pad;

    ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
    /* With a keyboard and mouse the arrow keys and Tab must not leave the
       text for the button. */
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, !in->controller);
    const bool pressed = ImGui::InvisibleButton("##dest", ImVec2(w, r.h));
    ImGui::PopItemFlag();
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (pressed) ImGui::OpenPopup("##destlist");
    int fill = hovered || state->listOpen ? 56 : 0;
    if (in->refuseShare > 0.0f) fill = 56 + (int)(199.0f * in->refuseShare);
    if (fill > 0)
        dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.x + w, r.y + r.h),
                          destColour(in->dest, fill));

    const ImU32 col = fill > 140 ? IM_COL32(0, 0, 0, 255) : destColour(in->dest, 255);
    const ImVec2 at(r.x + r.pad, r.y + r.pad);
    dl->PushClipRect(at, ImVec2(at.x + textW, r.y + r.h), true);
    dl->AddText(at, col, name);
    dl->PopClipRect();
    dl->AddText(ImVec2(at.x + textW, at.y), col, count);
    /* The arrow points the way the list opens. */
    const float ax = at.x + textW + countW + gap;
    const float ay = r.y + r.h * 0.5f;
    const float ah = arrow * 0.3f;
    if (in->rect.atTop)
        dl->AddTriangleFilled(ImVec2(ax, ay - ah), ImVec2(ax + arrow, ay - ah),
                              ImVec2(ax + arrow * 0.5f, ay + ah), col);
    else
        dl->AddTriangleFilled(ImVec2(ax, ay + ah), ImVec2(ax + arrow * 0.5f, ay - ah),
                              ImVec2(ax + arrow, ay + ah), col);
    return w;
}

/* The list of destinations, each in its colour. Returns the one picked, or
   -1. */
static int drawDestList(const HudChatLineIn *in, HudChatLineState *state) {
    const HudChatRect &r = in->rect;
    int picked = -1;
    state->listId = ImGui::GetID("##destlist");
    ImGui::SetNextWindowPos(ImVec2(r.x, r.atTop ? r.y + r.h : r.y),
                            ImGuiCond_Always, ImVec2(0.0f, r.atTop ? 0.0f : 1.0f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 225));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(r.pad, r.pad));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(r.pad, r.pad));
    state->listOpen = ImGui::BeginPopup("##destlist", ImGuiWindowFlags_NoMove);
    if (state->listOpen) {
        for (int i = 0; i < HUD_CHAT_DEST_COUNT; i++) {
            const HudChatDest d = (HudChatDest)i;
            if (!hudChatDestOffered(d, in->haveSelected)) continue;
            ImGui::PushStyleColor(ImGuiCol_Text, destColour(d, 255));
            ImGui::PushStyleColor(ImGuiCol_Header, destColour(d, 70));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, destColour(d, 96));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, destColour(d, 120));
            if (ImGui::Selectable(in->names[i], d == in->dest)) picked = i;
            ImGui::PopStyleColor(4);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return picked;
}

HudChatLineOut hudChatLineDraw(const HudChatLineIn *in, HudChatLineState *state,
                               char *text, size_t textSize) {
    HudChatLineOut out = {};
    out.picked = -1;
    const HudChatRect &r = in->rect;
    ImGuiContext &g = *ImGui::GetCurrentContext();

    ImGui::SetNextWindowPos(ImVec2(r.x, r.y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(r.w, r.h), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, HUD_CHAT_BG_ALPHA));
    ImGui::Begin(HUD_CHAT_LINE_WINDOW, nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                 ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
    /* PushFont takes a size before ImGui's own scales, which the touch layout
       sets; the rect's is in pixels. */
    ImGui::PushFont(nullptr, r.fontPx / (g.IO.FontGlobalScale * g.Style.FontScaleMain *
                                         g.Style.FontScaleDpi));

    const bool lineFocused = ImGui::IsWindowFocused();
    /* The caret already marks the text, so no focus outline round it. */
    if (lineFocused && !in->controller) g.NavCursorVisible = false;

    const float destW = drawDestButton(in, state);
    out.picked = drawDestList(in, state);

    /* The caret. A modal popup still on its way out (quick chat hands over
       from inside one) keeps the focus to itself, so the request waits for
       it, and it stands until the text really has the caret. It also waits
       for a press on the destination, or on any other item, to be let go:
       asking takes the item's active id away, and the click never lands. */
    const bool pressing = ImGui::IsMouseDown(ImGuiMouseButton_Left) && g.ActiveId != 0;
    if (state->retry > 0) state->retry--;
    if (state->wantCaret && state->retry == 0 && !state->listOpen && !pressing &&
        ImGui::GetTopMostPopupModal() == nullptr) {
        ImGui::SetWindowFocus();
        ImGui::SetKeyboardFocusHere(0);
        state->retry = 3;
    }

    const float textX = destW + r.pad;
    ImGui::SetCursorScreenPos(ImVec2(r.x + textX, r.y));
    ImGui::SetNextItemWidth(r.w - textX - r.pad);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, r.pad));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, destColour(in->dest, 255));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, destColour(in->dest, 255));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, destColour(in->dest, 90));
    out.enter = ImGui::InputText("##text", text, textSize,
                                 ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_CallbackCompletion,
                                 tabCallback);
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(2);

    const ImGuiID textId = ImGui::GetItemID();
    out.edited   = ImGui::IsItemEdited();
    state->caret = ImGui::IsItemActive();
    if (state->caret && state->wantCaret) {
        if (ImGuiInputTextState *st = ImGui::GetInputTextState(textId)) {
            if (state->selectAll) st->SelectAll();
            else                  st->SetSelection(st->TextLen, st->TextLen);
        }
        state->wantCaret = false;
        state->selectAll = false;
        state->retry     = 0;
    }
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    out.clickedAway = ImGui::IsItemDeactivated() && clicked && g.HoveredWindow == nullptr;

    if (lineFocused || state->caret) {
        if (!g.IO.KeyCtrl && !g.IO.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Tab, false))
            out.step = g.IO.KeyShift ? -1 : 1;
        /* ImGui moves its focus on keys nobody owns. A line driven with the
           pad keeps the arrows, which are how the pad gets to the
           destination. */
        ImGui::SetKeyOwner(ImGuiKey_Tab, textId);
        if (!in->controller) {
            ImGui::SetKeyOwner(ImGuiKey_UpArrow, textId);
            ImGui::SetKeyOwner(ImGuiKey_DownArrow, textId);
        }
    }

    /* The line has the focus but the text lost the caret (Enter takes it
       out, and so do the list and a click beside the text): put it back at
       the end, once the mouse button is up. */
    if (lineFocused && !state->caret && !state->wantCaret && !state->listOpen &&
        !in->controller && !in->touch && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        state->wantCaret = true;
    /* A pick from the list goes back to typing for everybody. */
    if (out.picked >= 0) state->wantCaret = true;

    if (in->waitShare > 0.0f) {
        const float t = r.fontPx * 0.12f < 2.0f ? 2.0f : r.fontPx * 0.12f;
        const float share = in->waitShare > 1.0f ? 1.0f : in->waitShare;
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(r.x, r.y + r.h - t), ImVec2(r.x + r.w * share, r.y + r.h),
            destColour(in->dest, 220));
    }

    state->focused = ImGui::IsWindowFocused() || state->caret || state->listOpen;
    ImGui::PopFont();
    ImGui::End();
    return out;
}

void hudChatLineClosed(HudChatLineState *state) {
    ImGuiContext *g = ImGui::GetCurrentContext();
    if (g && state->listId != 0) {
        for (int i = 0; i < g->OpenPopupStack.Size; i++) {
            if (g->OpenPopupStack[i].PopupId != state->listId) continue;
            ImGui::ClosePopupToLevel(i, false);
            break;
        }
    }
    *state = HudChatLineState();
}
