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
 *Name:          Settings Skin Turntable
 *Filename:      settings_skin_turntable.cpp
 *Purpose:
 *  See settings_skin_turntable.h.
 *********************************************************/

#include "settings_skin_turntable.h"

#include <cmath>
#include <cstring>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"   /* ImGuiItemFlags_NoNav */
#include "imgui_dialog_utils.h"  /* imguiDrawSpinningShield */

#include "../../lang.h"
#include "../scene3d_skin_host.h"
#include "../sdl3draw.h"
#include "../skin_source.h"
#include "../skin_turntable_3d.h"

/* Turned by hand so far, in radians; whether it turns by itself; and
 * whether the press on it now has been a drag, which is not a click. */
static float s_handTurn = 0.0f;
static bool  s_turning = true;
static bool  s_dragged = false;

bool settingsSkinTurntableAvailable(void) {
    return skinTurntable3dCanDraw();
}

float settingsSkinTurntableWidth(void) {
    return std::floor(ImGui::GetFontSize() * SETTINGS_SKIN_TURNTABLE_FONTS);
}

void settingsSkinTurntable(const char *rowId, const char *rowPath) {
    const float side = settingsSkinTurntableWidth();
    /* Drawn at the display's own pixels, so it is as sharp as the text. */
    float density = ImGui::GetIO().DisplayFramebufferScale.x;
    if (!(density > 0.0f)) density = 1.0f;
    const int px = (int)std::lround(side * density);

    /* The skin the game draws: its id and its source's serial, read under
       the lock, since a pick replaces the source. */
    char activeId[SKIN_ID_MAX];
    uint64_t serial = 0;
    skinSourceLock();
    SDL_strlcpy(activeId, skinGetActive(), sizeof(activeId));
    serial = skinSourceSerial(skinGetActiveSource());
    skinSourceUnlock();
    SkinTurntableTarget want;
    skinTurntableTargetFor(&want, rowId != nullptr ? rowId : activeId,
                           rowPath != nullptr ? rowPath : "", activeId, serial,
                           scene3dSkinHostStandIn());

    /* Scrolled out of sight: its room is kept and nothing is drawn, so its
       views are let go of soon after (skinTurntable3dReleaseIfUnseen). */
    if (!ImGui::IsRectVisible(ImVec2(side, side))) {
        ImGui::Dummy(ImVec2(side, side));
        return;
    }

    /* One group, so the note stays under the picture wherever the host has
       put it. */
    ImGui::BeginGroup();
    const bool dragging = ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                          s_dragged;
    SkinTurntable3dShown shown;
    SDL_Texture *tex = skinTurntable3dRender(&want, sdl3DrawGetRenderer(), px,
                                             s_handTurn,
                                             s_turning && !dragging, &shown);

    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 end(at.x + side, at.y + side);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, end, ImGui::GetColorU32(ImGuiCol_FrameBg));
    if (tex != nullptr) {
        dl->AddImage((ImTextureID)tex, at, end);
    }
    if (shown.loading) {
        /* In the middle of an empty box, or in the corner over the last
           skin's picture. */
        const float r = ImGui::GetFontSize() * (tex != nullptr ? 0.45f : 0.8f);
        const ImVec2 centre = tex != nullptr
            ? ImVec2(end.x - r * 1.6f, end.y - r * 1.6f)
            : ImVec2(at.x + side * 0.5f, at.y + side * 0.5f);
        imguiDrawSpinningShield(dl, centre, r * 0.80f, r,
                                (float)SDL_GetTicks() * 0.004f,
                                ImGui::GetColorU32(ImGuiCol_Text), true);
    }
    dl->AddRect(at, end, ImGui::GetColorU32(ImGuiCol_Border));

    /* The press: a drag turns it by hand, a click stops or starts it. Not a
       place the keyboard's or the controller's focus stops at. */
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("##skinTurntable", ImVec2(side, side));
    ImGui::PopItemFlag();
    if (ImGui::IsItemActive() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
        s_dragged = true;
        s_handTurn -= ImGui::GetIO().MouseDelta.x / side * 3.14159265f;
    }
    if (ImGui::IsItemDeactivated()) {
        if (!s_dragged) s_turning = !s_turning;
        s_dragged = false;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        ImGui::SetTooltip("%s", langGetText(STR_DLGSKIN_TURNTABLE_TIP));
    }

    if (shown.note) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + side);
        ImGui::PushStyleColor(ImGuiCol_Text,
                              ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", langGetText(STR_DLGSKIN_TURNTABLE_2D_NOTE));
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }
    ImGui::EndGroup();
}
