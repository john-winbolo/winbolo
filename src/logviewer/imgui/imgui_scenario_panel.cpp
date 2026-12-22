/*
 * imgui_scenario_panel.cpp - a scenario's panel square in the Log Viewer
 *
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * The list the followed player would have had on screen at the playhead,
 * drawn through the same scenario_panel_draw.cpp the game uses, with nothing
 * faded, in a square window that resizes from 128 pixels (one a panel unit)
 * up to the shorter side of the viewport. The row is chosen by
 * lv_screenFollowedPanelRow and the timer counts on the server's tick at the
 * playhead, which is the clock the scenario set its targets on.
 *
 * The status line is drawn here too, since it is the same kind of thing: the
 * followed player's line, along the top of the viewport, with its countdown
 * on the same clock.
 */

#include "imgui_scenario_panel.h"
#include "imgui_main_menu.h"
#include "imgui_dock.h"
#include "imgui.h"
#include "../../gui/lang.h"
/* Plain C, with nothing but the public scenario_panel.h behind it. */
#include "../lv_presentation.h"
#include "../../gui/sdl3/scenario_panel_draw.h"
/* The playhead's list, status line and their drawing, which the embedded
 * reel's copy of them reads through too. */
#include "../lv_scn_overlay.h"

#include <cfloat>
#include <cstdio>
#include <cstring>

/* The square's side in screen pixels. Starts at one pixel a panel unit; the
 * preference and a resize drag change it. */
static int s_side = LV_SCN_PANEL_SIDE_MIN;

int lv_imgui_scenario_panel_side(void) {
    return s_side;
}

void lv_imgui_scenario_panel_set_side(int side) {
    s_side = (side < LV_SCN_PANEL_SIDE_MIN) ? LV_SCN_PANEL_SIDE_MIN : side;
}

/* What the size callback needs: the window's size around its content (title
 * bar and padding) and the range the content's side may take. */
typedef struct {
    ImVec2 frame;
    float  sideMin;
    float  sideMax;
} LvScnPanelFit;

/* Keeps the content square while the window is resized. The edge the drag
 * moves decides the side: whichever of width and height changed the more. */
static void lvScnPanelSquare(ImGuiSizeCallbackData *data) {
    const LvScnPanelFit *fit = (const LvScnPanelFit *)data->UserData;
    float dx = data->DesiredSize.x - data->CurrentSize.x;
    float dy = data->DesiredSize.y - data->CurrentSize.y;
    float side = (dx * dx >= dy * dy) ? data->DesiredSize.x - fit->frame.x
                                      : data->DesiredSize.y - fit->frame.y;

    if (side < fit->sideMin) side = fit->sideMin;
    if (side > fit->sideMax) side = fit->sideMax;
    data->DesiredSize = ImVec2(side + fit->frame.x, side + fit->frame.y);
}

static float lvScnPanelMin(float a, float b) {
    return (a < b) ? a : b;
}

/* Read by the callback inside Begin, and by the window to turn its size back
 * into a side. */
static LvScnPanelFit s_fit;

/* The list parsed from the row at the playhead. Static because it is several
 * kilobytes. */
static ScnPanelList s_list;

void lv_imgui_scenario_panel_window(bool logLoaded) {
    ScnPanelDrawEnv env;

    /* Reset Windows puts the square back to its smallest. Ahead of the
     * returns below, so the reset takes whether or not the panel is drawn
     * on the frame it was asked for. */
    if (lv_g_reset_window_positions) {
        s_side = LV_SCN_PANEL_SIDE_MIN;
    }

    if (!logLoaded || !lv_g_show_scenario_panel_window) {
        return;
    }

    /* The row the followed player saw, and the clock, their tank, the
     * names, the tiles and the yaw to draw it with (lv_scn_overlay.h). */
    if (!lv_scnPanelTake(&s_list, &env)) {
        return;
    }

    {
        LvScnPanelFit    &fit   = s_fit;
        const ImGuiStyle &style = ImGui::GetStyle();
        /* A panel that sat in the dock when the dock was turned off goes
         * back to its default place, the same as a reset. */
        bool to_default = lv_g_reset_window_positions ||
                          lv_imgui_dock_take_float_reset("###lvscnpanel");
        ImGuiCond cond = to_default ? ImGuiCond_Always
                                    : ImGuiCond_FirstUseEver;
        ImVec2 vp = ImGui::GetMainViewport()->Size;
        float  side;

        /* Title bar and padding: the window is this much bigger than the
         * square it holds. */
        fit.frame   = ImVec2(style.WindowPadding.x * 2.0f,
                             style.WindowPadding.y * 2.0f +
                                 ImGui::GetFrameHeight());
        fit.sideMin = (float)LV_SCN_PANEL_SIDE_MIN;
        fit.sideMax = lvScnPanelMin(vp.x - fit.frame.x, vp.y - fit.frame.y);
        if (fit.sideMax < fit.sideMin) fit.sideMax = fit.sideMin;

        side = (float)s_side;
        if (side > fit.sideMax) side = fit.sideMax;

        /* Left of Game Information, which sits 280 wide against the right
         * edge, and no further left than the viewport's own edge. */
        {
            float x = vp.x - 280 - 10 - side - 30;
            if (x < 0.0f) x = 0.0f;
            ImGui::SetNextWindowPos(ImVec2(x, 30), cond);
        }
        ImGui::SetNextWindowSize(ImVec2(side + fit.frame.x, side + fit.frame.y),
                                 cond);
        /* Floating, the window is held square. In the dock its slot is as
         * wide as the dock and as tall as the user makes it, so nothing is
         * held and the square is drawn as big as the slot allows. */
        if (!lv_imgui_dock_window_is_docked("###lvscnpanel")) {
            ImGui::SetNextWindowSizeConstraints(
                ImVec2(fit.sideMin + fit.frame.x, fit.sideMin + fit.frame.y),
                ImVec2(fit.sideMax + fit.frame.x, fit.sideMax + fit.frame.y),
                lvScnPanelSquare, &fit);
        }
    }

    char title[128];
    snprintf(title, sizeof(title), "%s###lvscnpanel",
             langGetText(STR_SCNPANEL_SETTINGS_TITLE));
    if (ImGui::Begin(title, &lv_g_show_scenario_panel_window,
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse)) {
        ImVec2          origin = ImGui::GetCursorScreenPos();
        ImVec2          avail  = ImGui::GetContentRegionAvail();
        float           side   = lvScnPanelMin(avail.x, avail.y);
        bool            docked = ImGui::IsWindowDocked();

        if (side < 1.0f) side = 1.0f;
        /* A slot in the dock is seldom square: centre the square across it. */
        if (docked && avail.x > side) {
            origin.x += (float)(int)((avail.x - side) * 0.5f);
            ImGui::SetCursorScreenPos(origin);
        }
        env.scale      = side / (float)SCN_PANEL_UNITS;
        /* The square's room in the layout. */
        ImGui::Dummy(ImVec2(side, side));
        scnPanelDraw(&s_list, origin.x, origin.y, &env);
        /* Kept for the preference, which is saved on exit. Taken from the
         * window's size by the same sum that sets it, so a restart puts it
         * back exactly. A side at the viewport's limit and below the one
         * kept is the size constraint shrinking the window to fit a smaller
         * viewport, not the user resizing it, and is not kept: otherwise one
         * session in a small window would shrink the square for good. The
         * size of a slot in the dock is not the floating window's size, and
         * is not kept either. */
        if (!docked) {
            ImVec2 win     = ImGui::GetWindowSize();
            float  kept    = lvScnPanelMin(win.x - s_fit.frame.x,
                                           win.y - s_fit.frame.y);
            int    keptInt = (int)(kept + 0.5f);
            bool   clamped = kept >= s_fit.sideMax - 0.5f && keptInt < s_side;

            if (!clamped) {
                lv_imgui_scenario_panel_set_side(keptInt);
            }
        }
    }
    ImGui::End();
}

void lv_imgui_scenario_status(bool logLoaded) {
    char     line[SCN_STATUS_LINE_MAX];

    if (!logLoaded) {
        return;
    }
    if (!lv_scnStatusTake(line, sizeof(line))) {
        return;
    }

    ImDrawList *dl   = ImGui::GetForegroundDrawList();
    ImFont     *font = ImGui::GetFont();
    if (dl == nullptr || font == nullptr) {
        return;
    }
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    /* Half again the interface's text, and just under the menu bar, which
       is where the top of the game view starts. */
    const float  height = ImGui::GetFontSize() * 1.5f;
    const ImVec2 size   = font->CalcTextSizeA(height, FLT_MAX, 0.0f, line);
    /* Centred over the map, which is what the sidebars leave of the window,
       and under the top sidebar when there is one. */
    int dockL = 0, dockT = 0, dockR = 0;
    lv_imgui_dock_margins(&dockL, &dockT, &dockR, nullptr);
    const float  mapW   = vp->Size.x - (float)(dockL + dockR);
    const float  px     = vp->Pos.x + (float)dockL + (mapW - size.x) * 0.5f;
    const float  py     = vp->Pos.y + ImGui::GetFrameHeight() + (float)dockT + 4.0f;
    lv_scnOutlinedText(dl, font, height, ImVec2(px, py), 1.0f, line);
}
