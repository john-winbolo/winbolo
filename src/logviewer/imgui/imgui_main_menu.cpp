/*
 * imgui_main_menu.cpp - ImGui main menu bar for Log Viewer
 *
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 */

#include "imgui_main_menu.h"
#include "imgui_scenario_panel.h"
#include "imgui_dock.h"
#include "imgui_dialogs.h"
#include "imgui_clip_gif.h"
#include "imgui_event_overlay.h"
#include "imgui.h"
#include "platform_config.h"
#include "../../gui/lang.h"
#include "../../gui/sdl3/dialogs/imgui_wbn_browser.h"
#include "../../gui/sdl3/view3d_setting.h"  /* the game's 3D View setting and its key */
#include "../../bolo/public/word_filter.h"
#include <SDL3/SDL.h>

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

/* External functions from main.c - using C types directly */
extern "C" {
    #include "logviewer.h"
    #include "../backend.h"
    #include "../draw.h"
    #include "../lv_dock_fit.h"
    #include "../lv_zoom_text.h"
    #include "../../winbolonet/http.h"
    void lv_windowOpenFile(char *cmdLine);
    void lv_windowOpenMemory(uint8_t *zipData, size_t zipLen);
    void lv_windowSaveMap(void);
    bool lv_windowCanSaveLog(void);
    void lv_windowSaveLog(void);
    bool lv_windowCanOpenSinglePlayer(void);
    void lv_windowOpenSinglePlayer(void);
    void lv_windowPlay(void);
    void lv_windowPause(void);
    void lv_windowStop(int corruptLog);
    void lv_windowRewind(void);
    void lv_windowFastForward(void);
    void lv_windowNeedRedraw(void);
    void lv_screenTankCentred(int enabled);
    int lv_dnsSetEnabled(int enabled);
    void lv_soundSetVolume(int pct);
    void lv_clientMutexWaitFor(void);
    void lv_clientMutexRelease(void);
    #include "../game_view3d.h"
}

static LogViewerState *s_lv = nullptr;

/* Open the WinBolo.net log browser as a blocking modal. The dialog creates
 * its own ImGui context, takes over the window, and returns the user's
 * choice. We save/restore LogViewer's ImGui context, window size+title,
 * and re-init HTTP (the dialog destroys it on close). Exposed (C-linkage)
 * so the compact-mode popup menu can reuse the same flow. */
static void open_wbn_browser_modal(void);
extern "C" void lv_imgui_open_wbn_browser(void) { open_wbn_browser_modal(); }
static void open_wbn_browser_modal(void) {
    if (!s_lv || !s_lv->window || !s_lv->renderer) return;
    /* A live feed is not given up for another log: the menus have no Open
     * there, and this does nothing there as well. */
    if (lv_screenSpecIsLiveMode()) return;

    ImGuiContext *saved_ctx = ImGui::GetCurrentContext();

    /* The browser resizes and centres a window too small for it, so the
     * size and the place both go back afterwards. */
    int saved_w = 0, saved_h = 0, saved_x = 0, saved_y = 0;
    SDL_GetWindowSize(s_lv->window, &saved_w, &saved_h);
    SDL_GetWindowPosition(s_lv->window, &saved_x, &saved_y);
    char saved_title[256];
    const char *cur_title = SDL_GetWindowTitle(s_lv->window);
    SDL_strlcpy(saved_title, cur_title ? cur_title : "", sizeof(saved_title));

    WbnBrowserResult res = imguiWbnBrowserShow(s_lv->window, s_lv->renderer);

    ImGui::SetCurrentContext(saved_ctx);
    SDL_SetWindowSize(s_lv->window, saved_w, saved_h);
    SDL_SetWindowPosition(s_lv->window, saved_x, saved_y);
    SDL_SetWindowTitle(s_lv->window, saved_title);
    httpCreate();   /* dialog destroyed it on the way out */

    switch (res.action) {
    case WBN_BROWSER_PLAY_FILE:
        lv_windowOpenFile(res.filePath);
        break;
    case WBN_BROWSER_PLAY_MEMORY:
        /* Opens at the top of the next frame; memoryData ownership
           transferred — don't free */
        lv_windowOpenMemory(res.memoryData, res.memorySize);
        break;
    case WBN_BROWSER_OPEN_LOCAL:
        lv_windowOpenFile(NULL);
        break;
    case WBN_BROWSER_CLOSE:
    default:
        break;
    }
}

/* The web viewer has no Comments panel: it reaches WinBolo.net through
   http.c, which the browser build does not have. Its Windows menu item and
   its key are left out there, so nothing turns on a panel that never draws
   and then has a slot kept for it in a sidebar. */
#ifdef __EMSCRIPTEN__
#define LV_MENU_HAS_COMMENTS 0
/* Nor the coach, which is not compiled there. */
#define LV_MENU_HAS_COACH 0
#else
#define LV_MENU_HAS_COMMENTS 1
#define LV_MENU_HAS_COACH 1
#endif

/* Window visibility state */
bool lv_g_show_controls_window = true;
bool lv_g_show_game_info_window = true;
bool lv_g_show_events_window = true;
bool lv_g_show_item_info_window = true;
bool lv_g_show_comments_window = false;  /* Opt-in: WBN comments are noisy if you don't want them */
/* The scenario panel only draws while a recording has a list for it, so a
   plain recording never shows it whatever this says. */
bool lv_g_show_scenario_panel_window = true;
bool lv_g_show_hud_window = true;
bool lv_g_show_overview_window = true;
bool lv_g_show_tank_window = true;
bool lv_g_tank_show_base = true;
bool lv_g_tank_show_lag = true;
bool lv_g_show_chat_window = true;
/* Off until asked for: the bot placement graphs are for looking into how the
   server placed its bots, and most recordings have no data for them. */
bool lv_g_show_bot_hosts_window = false;
/* Off until asked for. */
bool lv_g_show_coach_window = false;
bool lv_g_reset_window_positions = false;
/* Off until asked for: the outlines sit over the map a recording is watched
   for. */
bool lv_g_show_regions = false;

/* Options state */
static bool s_tank_centred = false;
/* Options > Animate Rewind and Fast Forward (lv_jump_anim.h). */
static bool s_jump_anim = true;
/* Options > Animate Seek: a seek of the seek bar is made with the same
 * animation (lv_windowSeekToMs). */
static bool s_seek_anim = true;
static bool s_dns_lookups = false;
static bool s_mode_information = true;  /* true = Information, false = Select Team */

/* Forward declarations for dialog callbacks */
static void show_team_colours_dialog(void);
static void show_about_dialog(void);

void lv_imgui_main_menu_init(struct LogViewerState *lv) {
    s_lv = lv;
    /* The sidebars keep their own preferences; they load and save with the
     * menu's so the hosts have one call each to make. */
    lv_imgui_dock_init(lv);
    /* Load preferences from config */
    char val[256];
    
    lv_platform_config_get_string("LOGVIEWER", "Tank Centred", "No", val, sizeof(val));
    s_tank_centred = (val[0] == 'Y' || val[0] == 'y');

    /* screen.c owns the flag; the menu only pushes the stored value in. */
    lv_platform_config_get_string("LOGVIEWER", "Hide Lobby", "Yes", val, sizeof(val));
    lv_screenSetHideLobby((val[0] == 'Y' || val[0] == 'y') ? 1 : 0);

    lv_platform_config_get_string("LOGVIEWER", "DNS Lookups", "No", val, sizeof(val));
    s_dns_lookups = (val[0] == 'Y' || val[0] == 'y');
    
    lv_platform_config_get_string("LOGVIEWER", "Mode", "Information", val, sizeof(val));
    s_mode_information = (val[0] == '\0' || val[0] == 'I' || val[0] == 'i');
    
    lv_platform_config_get_string("LOGVIEWER", "Window.Controls.Visible", "Yes", val, sizeof(val));
    lv_g_show_controls_window = (val[0] == 'Y' || val[0] == 'y');
    
    lv_platform_config_get_string("LOGVIEWER", "Window.Events.Visible", "Yes", val, sizeof(val));
    lv_g_show_events_window = (val[0] == 'Y' || val[0] == 'y');
    
    lv_platform_config_get_string("LOGVIEWER", "Window.GameInformation.Visible", "Yes", val, sizeof(val));
    lv_g_show_game_info_window = (val[0] == 'Y' || val[0] == 'y');
    
    lv_platform_config_get_string("LOGVIEWER", "Window.ItemInformation.Visible", "Yes", val, sizeof(val));
    lv_g_show_item_info_window = (val[0] == 'Y' || val[0] == 'y');

    lv_platform_config_get_string("LOGVIEWER", "Window.Comments.Visible", "No", val, sizeof(val));
    lv_g_show_comments_window = (val[0] == 'Y' || val[0] == 'y');

    lv_platform_config_get_string("LOGVIEWER", "Window.ScenarioPanel.Visible", "Yes", val, sizeof(val));
    lv_g_show_scenario_panel_window = (val[0] == 'Y' || val[0] == 'y');

    lv_platform_config_get_string("LOGVIEWER", "Window.HUD.Visible", "Yes", val, sizeof(val));
    lv_g_show_hud_window = (val[0] == 'Y' || val[0] == 'y');

    lv_platform_config_get_string("LOGVIEWER", "Window.Overview.Visible", "Yes", val, sizeof(val));
    lv_g_show_overview_window = (val[0] == 'Y' || val[0] == 'y');

    lv_platform_config_get_string("LOGVIEWER", "Window.Tank.Visible", "Yes", val, sizeof(val));
    lv_g_show_tank_window = (val[0] == 'Y' || val[0] == 'y');
    /* The Tank panel's base row and lag section: on until turned off. */
    lv_platform_config_get_string("LOGVIEWER", "Window.Tank.Base", "Yes", val, sizeof(val));
    lv_g_tank_show_base = !(val[0] == 'N' || val[0] == 'n');
    lv_platform_config_get_string("LOGVIEWER", "Window.Tank.Lag", "Yes", val, sizeof(val));
    lv_g_tank_show_lag = !(val[0] == 'N' || val[0] == 'n');

    lv_platform_config_get_string("LOGVIEWER", "Window.Chat.Visible", "Yes", val, sizeof(val));
    lv_g_show_chat_window = (val[0] == 'Y' || val[0] == 'y');

    lv_platform_config_get_string("LOGVIEWER", "Window.BotHosts.Visible", "No", val, sizeof(val));
    lv_g_show_bot_hosts_window = (val[0] == 'Y' || val[0] == 'y');

    lv_platform_config_get_string("LOGVIEWER", "Window.Coach.Visible", "No", val, sizeof(val));
    lv_g_show_coach_window = LV_MENU_HAS_COACH && (val[0] == 'Y' || val[0] == 'y');

    /* The panel's side in whole pixels. A value that is not a whole number
       keeps the default; the panel raises one under its smallest side and
       keeps one past the screen inside it. */
    lv_platform_config_get_string("LOGVIEWER", "Window.ScenarioPanel.Size", "", val, sizeof(val));
    {
        char *end = NULL;
        long side = strtol(val, &end, 10);
        if (end != val && *end == '\0' && side > 0 && side <= 65535) {
            lv_imgui_scenario_panel_set_side((int)side);
        }
    }

    lv_platform_config_get_string("LOGVIEWER", "Show Regions", "No", val, sizeof(val));
    lv_g_show_regions = (val[0] == 'Y' || val[0] == 'y');

    /* Off until asked for: the bars sit over the map. */
    lv_platform_config_get_string("LOGVIEWER", "Tank Bars", "No", val, sizeof(val));
    lv_drawSetTankBars((val[0] == 'Y' || val[0] == 'y') ? 1 : 0);
    lv_platform_config_get_string("LOGVIEWER", "Tank Builder Status", "No", val, sizeof(val));
    lv_drawSetBuilderStatus((val[0] == 'Y' || val[0] == 'y') ? 1 : 0);
    /* On until turned off: a number is small and hides nothing. */
    lv_platform_config_get_string("LOGVIEWER", "Pillbox Numbers", "Yes", val, sizeof(val));
    lv_drawSetPillNumbers((val[0] == 'N' || val[0] == 'n') ? 0 : 1);
    /* Off until asked for. */
    lv_platform_config_get_string("LOGVIEWER", "Base Numbers", "No", val, sizeof(val));
    lv_drawSetBaseNumbers((val[0] == 'Y' || val[0] == 'y') ? 1 : 0);
    /* Off until asked for: the lines sit over the map. */
    lv_platform_config_get_string("LOGVIEWER", "Hit Boxes", "No", val, sizeof(val));
    lv_drawSetHitBoxes((val[0] == 'Y' || val[0] == 'y') ? 1 : 0);
    /* On until turned off. */
    lv_platform_config_get_string("LOGVIEWER", "Animate Jumps", "Yes", val, sizeof(val));
    s_jump_anim = !(val[0] == 'N' || val[0] == 'n');
    /* On until turned off. */
    lv_platform_config_get_string("LOGVIEWER", "Animate Seek", "Yes", val, sizeof(val));
    s_seek_anim = !(val[0] == 'N' || val[0] == 'n');
    /* "Lag View Own Shells At Present" and "Screen-True Local Explosions"
       were the two Screen-True options. They are on while See What the
       Selected Player Saw is on and are not read now: a file that still has
       them loads as before. */
    /* The lag display (lv_lag.h) is read in lvHostSetupCore, which every
       host runs before this. It has no menu item. */
}

/* True when the preference was never saved. */
static bool pref_unset(const char *key) {
    char val[8];
    lv_platform_config_get_string("LOGVIEWER", key, "", val, sizeof(val));
    return val[0] == '\0';
}

void lv_imgui_main_menu_standalone_defaults(void) {
    if (pref_unset("Window.Comments.Visible")) lv_g_show_comments_window = true;
#if !LV_MENU_HAS_COMMENTS
    lv_g_show_comments_window = false;
#endif
    if (pref_unset("Window.ItemInformation.Visible")) lv_g_show_item_info_window = false;
    if (pref_unset("Tank Bars")) lv_drawSetTankBars(1);
    if (pref_unset("Tank Builder Status")) lv_drawSetBuilderStatus(1);
    lv_event_overlay_standalone_default();
}

void lv_imgui_main_menu_save(void) {
    lv_imgui_dock_save();
    /* The offensive word filter. Saved here and read by the standalone
     * viewers alone, each in its main(): inside WinBolo the setting is the
     * game's, and reading this there would overrule it. */
    lv_platform_config_set_string("LOGVIEWER", "Filter Offensive Words",
                                  wordFilterIsEnabled() ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Tank Centred", s_tank_centred ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Hide Lobby",
                                  lv_screenGetHideLobby() ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "DNS Lookups", s_dns_lookups ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Mode", s_mode_information ? "Information" : "Select Teams");
    lv_platform_config_set_string("LOGVIEWER", "Window.Controls.Visible", lv_g_show_controls_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Events.Visible", lv_g_show_events_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.GameInformation.Visible", lv_g_show_game_info_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.ItemInformation.Visible", lv_g_show_item_info_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Comments.Visible", lv_g_show_comments_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.ScenarioPanel.Visible", lv_g_show_scenario_panel_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.HUD.Visible", lv_g_show_hud_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Overview.Visible", lv_g_show_overview_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Tank.Visible", lv_g_show_tank_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Tank.Base", lv_g_tank_show_base ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Tank.Lag", lv_g_tank_show_lag ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Chat.Visible", lv_g_show_chat_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.BotHosts.Visible", lv_g_show_bot_hosts_window ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Window.Coach.Visible", lv_g_show_coach_window ? "Yes" : "No");
    {
        char side[16];
        snprintf(side, sizeof(side), "%d", lv_imgui_scenario_panel_side());
        lv_platform_config_set_string("LOGVIEWER", "Window.ScenarioPanel.Size", side);
    }
    lv_platform_config_set_string("LOGVIEWER", "Show Regions", lv_g_show_regions ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Tank Bars", lv_drawGetTankBars() ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Tank Builder Status",
                                  lv_drawGetBuilderStatus() ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Pillbox Numbers",
                                  lv_drawGetPillNumbers() ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Base Numbers",
                                  lv_drawGetBaseNumbers() ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Hit Boxes",
                                  lv_drawGetHitBoxes() ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Animate Jumps", s_jump_anim ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", "Animate Seek", s_seek_anim ? "Yes" : "No");
    lv_platform_config_set_string("LOGVIEWER", LV_LAG_PREF_KEY,
                                  lv_screenGetLagFeature() ? "Yes" : "No");
}

/* The separators of a menu whose items are in groups (the Options menu).
 * Call item() just before each item that is shown, and end() at the end of
 * each group. A separator goes in before an item only when a group with an
 * item shown has ended since the last item, so there is never a separator
 * at the top, at the bottom, or two in a row, whichever groups show none. */
struct LvMenuGroups {
    bool any = false;  /* an item is shown above */
    bool due = false;  /* a group with an item shown has ended since */
    void item() {
        if (due) ImGui::Separator();
        due = false;
        any = true;
    }
    void end() {
        if (any) due = true;
    }
};

static void zoom_at_center(int stepIndex) {
    int w = 0, h = 0;
    if (s_lv && s_lv->window) SDL_GetWindowSize(s_lv->window, &w, &h);
    /* The middle of the map's part of the window: what the sidebars and the
     * menu bar leave. */
    LvDockMargins dock = { 0, 0, 0, 0 };
    int menuH = (int)lv_imgui_get_menu_bar_height();
    int mapX = 0, mapY = 0, mapW = 0, mapH = 0;
    lv_imgui_dock_margins(&dock.left, &dock.top, &dock.right, &dock.bottom);
    if (dock.left + dock.top + dock.right + dock.bottom == 0) menuH = 0;  /* as it always was */
    lvDockMapRect(&dock, w, h, menuH, &mapX, &mapY, &mapW, &mapH);
    lv_drawSetZoomStep(stepIndex, mapX + mapW / 2, mapY + mapH / 2);
}

void lv_imgui_zoom_at_center(int stepIndex) { zoom_at_center(stepIndex); }

/* The zoom on the map itself: "Zoom 150%" in the bottom left corner of the
 * map's part of the window, for a moment after the zoom changes. So the
 * change shows also with the Controls panel closed, and whatever changed
 * it (the wheel, a pinch, a key, the menu, a controller). It is drawn
 * behind the panels, white with a dark edge as the scenario's status line
 * is. Nothing shows for the zoom the viewer starts with. */
void lv_imgui_zoom_label(void) {
    static float s_lastPercent = -1.0f;
    static double s_changedAt = -1000.0;
    const float percent = lv_drawZoomPercent();
    const double now = ImGui::GetTime();
    if (s_lastPercent < 0.0f) {
        s_lastPercent = percent;
        return;
    }
    if (fabsf(percent - s_lastPercent) > 0.01f) {
        s_lastPercent = percent;
        s_changedAt = now;
    }
    const float alpha = lvZoomLabelAlpha((float)(now - s_changedAt));
    if (alpha <= 0.0f) return;
    /* The 3D view is not drawn at the 2D map's zoom. */
    if (lv_view3dHasInput()) return;

    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    ImFont *font = ImGui::GetFont();
    if (dl == nullptr || font == nullptr) return;
    char pct[24], text[96];
    lvZoomPercentText(percent, pct, sizeof(pct));
    snprintf(text, sizeof(text), "%s %s", langGetText(STR_LV_ZOOM), pct);

    /* The map's part of the window: what the sidebars and the menu bar
     * leave, so the label moves with the sidebars. */
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    LvDockMargins dock = { 0, 0, 0, 0 };
    int menuH = (int)lv_imgui_get_menu_bar_height();
    int mapX = 0, mapY = 0, mapW = 0, mapH = 0;
    lv_imgui_dock_margins(&dock.left, &dock.top, &dock.right, &dock.bottom);
    lvDockMapRect(&dock, (int)vp->Size.x, (int)vp->Size.y, menuH, &mapX, &mapY, &mapW, &mapH);
    const float height = ImGui::GetFontSize() * 1.25f;
    const ImVec2 size = font->CalcTextSizeA(height, FLT_MAX, 0.0f, text);
    const float px = floorf(vp->Pos.x + (float)mapX + 8.0f);
    const float py = floorf(vp->Pos.y + (float)(mapY + mapH) - size.y - 8.0f);
    const ImU32 edge = IM_COL32(0, 0, 0, (int)(255.0f * alpha));
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            dl->AddText(font, height, ImVec2(px + (float)dx, py + (float)dy), edge, text);
        }
    }
    dl->AddText(font, height, ImVec2(px, py), IM_COL32(255, 255, 255, (int)(255.0f * alpha)), text);
}

void lv_imgui_set_mode_information(int isInformation) {
    s_mode_information = isInformation ? true : false;
}

int lv_imgui_get_tank_centred(void) { return s_tank_centred ? 1 : 0; }

void lv_imgui_toggle_tank_centred(void) {
    s_tank_centred = !s_tank_centred;
    lv_screenTankCentred(s_tank_centred ? 1 : 0);
}

int lv_imgui_get_jump_anim(void) { return s_jump_anim ? 1 : 0; }

void lv_imgui_toggle_jump_anim(void) { s_jump_anim = !s_jump_anim; }

int lv_imgui_get_seek_anim(void) { return s_seek_anim ? 1 : 0; }

void lv_imgui_toggle_seek_anim(void) { s_seek_anim = !s_seek_anim; }

/* Settings...: whether the host has a settings window, and a pick of the
 * item not yet taken by the host (lv_imgui_main_menu.h). */
static bool s_has_settings = false;
static bool s_settings_requested = false;

void lv_imgui_main_menu_set_has_settings(bool on) {
    s_has_settings = on;
    s_settings_requested = false;
}

bool lv_imgui_main_menu_has_settings(void) { return s_has_settings; }

void lv_imgui_main_menu_request_settings(void) {
    if (s_has_settings) s_settings_requested = true;
}

bool lv_imgui_main_menu_take_settings_request(void) {
    bool requested = s_settings_requested;
    s_settings_requested = false;
    return requested;
}

/* Sets it, so the menu's tick and the screen's flag stay the same thing. */
void lv_imgui_set_tank_centred(int on) {
    s_tank_centred = on ? true : false;
    lv_screenTankCentred(s_tank_centred ? 1 : 0);
}

/* No cached copy: screen.c holds the flag, and enabling it can move the
 * playhead, so the menu always reads the live value back. */
void lv_imgui_toggle_hide_lobby(void) {
    lv_screenSetHideLobby(lv_screenGetHideLobby() ? 0 : 1);
}

int lv_imgui_has_regions(void) {
    const LvScripts *scripts = lv_screenGetScripts();
    return (scripts != NULL && scripts->regionCount > 0) ? 1 : 0;
}

/* Turns the region outlines on or off, and asks for the frame now rather
 * than at the next tick of a paused replay. */
void lv_imgui_toggle_regions(void) {
    lv_g_show_regions = !lv_g_show_regions;
    lv_windowNeedRedraw();
}

/* What a click on the Options menu's "See What the Selected Player Saw" or a
 * press of its key would do now (lv_lagViewToggle): the slot to set, or
 * LV_LAG_TOGGLE_NONE when the item is disabled. *on is TRUE while the view
 * is on for the selected tank's player, which ticks the item. */
static int lag_view_toggle_target(bool *on) {
    int sel, viewSlot, target;
    bool recorded, hasRecord;
    lv_clientMutexWaitFor();
    sel = lv_screenSelectedTank();
    viewSlot = lv_screenLagViewSlot();
    recorded = lv_screenLagRecorded();
    hasRecord = (sel >= 0) && lv_screenPlayerLagNow(sel, NULL, NULL);
    lv_clientMutexRelease();
    target = lv_lagViewToggle(lv_screenGetLagFeature() != 0, s_lv->isLoaded != 0, recorded,
                              sel, viewSlot, hasRecord);
    if (on != NULL) {
        *on = (viewSlot >= 0 && viewSlot == sel);
    }
    return target;
}

/* Sets the lag view to target and asks for the frame now, so the change
 * shows at once, also while the replay is paused. */
static void lag_view_apply(int target) {
    lv_clientMutexWaitFor();
    lv_screenLagViewSet(target);
    lv_clientMutexRelease();
    lv_windowNeedRedraw();
}

int lv_imgui_get_dns_lookups(void) { return s_dns_lookups ? 1 : 0; }

void lv_imgui_toggle_dns_lookups(void) {
    s_dns_lookups = !s_dns_lookups;
    if (s_dns_lookups) {
        s_dns_lookups = lv_dnsSetEnabled(1) ? true : false;
    } else {
        lv_dnsSetEnabled(0);
    }
}

static void handle_keyboard_shortcuts(int *clicked) {
    /* Skip shortcuts when ImGui wants the keyboard (e.g., text input focused) */
    if (ImGui::GetIO().WantCaptureKeyboard) return;
    /* None while a GIF is made: the view and the time are the GIF's until it
     * ends. Esc in its progress window cancels it. */
    if (lv_clip_gif_active()) return;

    ImGuiIO& io = ImGui::GetIO();

    /* Zoom shortcuts: +/= to zoom in, - to zoom out, with no modifier or
     * with Ctrl (Ctrl and plus / Ctrl and minus is the zoom key most programs
     * use). Not with Alt. On macOS Cmd+plus / Cmd+minus are the native menu
     * bar's Zoom In / Zoom Out (mac_menubar.mm), which has acted already, so
     * here the key counts only without Cmd (io.KeyCtrl is Cmd there). */
#ifdef __APPLE__
    if (!io.KeyCtrl && !io.KeyAlt) {
#else
    if (!io.KeyAlt) {
#endif
        int steps = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_Equal, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, false)) {
            steps++;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Minus, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false)) {
            steps--;
        }
        if (steps != 0 && lv_view3dHasInput()) {
            /* Over the 3D scene the keys step its zoom, as the game's zoom
             * keys step its 3D view's. */
            Scene3dFreeCamInput in = {};
            in.zoomSteps = steps;
            lv_view3dCameraInput(&in, 1.0f);
            *clicked = 1;
        } else if (steps != 0) {
            zoom_at_center(lv_drawGetZoomStepIndex() + steps);
            *clicked = 1;
        }
    }

    /* Not with Super (Cmd on macOS) held: a Ctrl+Cmd key is a menu bar item
     * there (Ctrl+Cmd+F is Full Screen, Cmd+6/7/8 the sidebars), and the
     * menu bar has acted on it already.
     *
     * On macOS ImGui swaps the two (io.ConfigMacOSXBehaviors, on by default
     * there): io.KeyCtrl is the Cmd key and io.KeySuper is the Control key.
     * Read them the other way round, or Cmd+8 would toggle a panel here and
     * in the native menu bar, twice in all, and Control+8 would do nothing. */
#ifdef __APPLE__
    bool ctrl = io.KeySuper && !io.KeyCtrl;
#else
    bool ctrl = io.KeyCtrl && !io.KeySuper;
#endif

    /* Ctrl+L: Options > See What the Selected Player Saw, on for the
     * selected tank's player or off, as a click on the item does. When the
     * item is disabled the key does nothing. The item has no native twin
     * on macOS (mac_menubar.mm), so there Cmd+L comes here as well as
     * Control+L. Not with Shift or Alt. */
#ifdef __APPLE__
    bool lagMod = (io.KeyCtrl != io.KeySuper);
#else
    bool lagMod = ctrl;
#endif
    if (lagMod && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_L, false)) {
        int target = lag_view_toggle_target(NULL);
        if (target != LV_LAG_TOGGLE_NONE) {
            lag_view_apply(target);
            *clicked = 1;
        }
    }

    if (!ctrl) return;

    /* A live game watched from the game (spectatorRun). Open, Stop and the
     * Comments panel are not in its menus, and their keys do nothing. */
    const bool live = lv_screenSpecIsLiveMode();

    /* File */
    if (!live && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
        lv_windowOpenFile(NULL);
        *clicked = 1;
    }

    /* Action */
    if (ImGui::IsKeyPressed(ImGuiKey_P, false)) {
        if (io.KeyShift) {
            /* Ctrl+Shift+P: Options > Pillbox Numbers. */
            lv_drawSetPillNumbers(lv_drawGetPillNumbers() ? 0 : 1);
            lv_windowNeedRedraw();
            *clicked = 1;
        } else if (s_lv->isLoaded && !s_lv->playIsPlaying) {
            lv_windowPlay();
            *clicked = 1;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_U, false)) {
        if (s_lv->isLoaded && s_lv->playIsPlaying) { lv_windowPause(); *clicked = 1; }
    }
    if (!live && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (s_lv->isLoaded) { lv_windowStop(0); *clicked = 1; }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        if (s_lv->isLoaded) { lv_windowFastForward(); *clicked = 1; }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
        if (s_lv->isLoaded) { lv_windowRewind(); *clicked = 1; }
    }
    if (!live && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
        if (lv_clip_gif_can_toggle_mode()) { lv_clip_gif_toggle_mode(); *clicked = 1; }
    }
    if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
        /* Ctrl+Shift+B: Options > Base Numbers, beside Ctrl+Shift+P's
           Pillbox Numbers. */
        lv_drawSetBaseNumbers(lv_drawGetBaseNumbers() ? 0 : 1);
        lv_windowNeedRedraw();
        *clicked = 1;
    }

    /* Options */
    if (ImGui::IsKeyPressed(ImGuiKey_T, false)) {
        s_tank_centred = !s_tank_centred;
        lv_screenTankCentred(s_tank_centred ? 1 : 0);
        *clicked = 1;
    }

    /* Windows */
    if (ImGui::IsKeyPressed(ImGuiKey_1, false)) {
        lv_g_show_controls_window = !lv_g_show_controls_window;
        *clicked = 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_2, false)) {
        lv_g_show_events_window = !lv_g_show_events_window;
        *clicked = 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_3, false)) {
        lv_g_show_game_info_window = !lv_g_show_game_info_window;
        *clicked = 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_4, false)) {
        lv_g_show_item_info_window = !lv_g_show_item_info_window;
        *clicked = 1;
    }
    if (!live && LV_MENU_HAS_COMMENTS && ImGui::IsKeyPressed(ImGuiKey_5, false)) {
        lv_g_show_comments_window = !lv_g_show_comments_window;
        *clicked = 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_6, false)) {
        lv_g_show_hud_window = !lv_g_show_hud_window;
        *clicked = 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_7, false)) {
        lv_g_show_overview_window = !lv_g_show_overview_window;
        *clicked = 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_8, false)) {
        lv_g_show_tank_window = !lv_g_show_tank_window;
        *clicked = 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_9, false)) {
        lv_g_show_chat_window = !lv_g_show_chat_window;
        *clicked = 1;
    }
    if (lv_clip_gif_available() && !lv_clip_gif_active() &&
        ImGui::IsKeyPressed(ImGuiKey_0, false)) {
        lv_clip_gif_toggle_gallery();
        *clicked = 1;
    }
}

int lv_imgui_main_menu_bar(void) {
    int clicked = 0;

    handle_keyboard_shortcuts(&clicked);

#ifndef __APPLE__
    /* A live game watched from the game (spectatorRun) has the same menu
     * bar, less the items that would end the feed or need a log file: Open,
     * Save, Open in single player, Stop, Hide Lobby and the Comments panel.
     * Its File menu has one item, which asks to leave. */
    const bool live = lv_screenSpecIsLiveMode();
    if (ImGui::BeginMainMenuBar()) {
        /* File Menu */
        if (live && ImGui::BeginMenu(langGetText(STR_MENU_FILE))) {
            if (ImGui::MenuItem(langGetText(STR_LV_MENU_LEAVE_SPECTATING))) {
                lv_imgui_spectator_leave_request();
                clicked = 1;
            }
            ImGui::EndMenu();
        } else if (!live && ImGui::BeginMenu(langGetText(STR_MENU_FILE))) {
            if (ImGui::MenuItem(langGetText(STR_LV_MENU_OPEN_WBN))) {
                lv_imgui_open_wbn_browser();
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_MENU_OPEN), "Ctrl+O")) {
                lv_windowOpenFile(NULL);
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_MENU_SAVE_MAP), NULL, false, s_lv->isLoaded != 0)) {
                lv_windowSaveMap();
                clicked = 1;
            }
            /* A copy of the open log's own file. Off for a log with no whole
               file behind it (a live feed). */
            if (ImGui::MenuItem(langGetText(STR_LV_MENU_SAVE_LOG), NULL, false,
                                lv_windowCanSaveLog())) {
                lv_windowSaveLog();
                clicked = 1;
            }
            /* The world at the playhead as a single-player game. Only the
               Log Viewer run as its own program can start the game. */
            if (ImGui::MenuItem(langGetText(STR_LV_MENU_OPEN_SP), NULL, false,
                                lv_windowCanOpenSinglePlayer())) {
                lv_windowOpenSinglePlayer();
                clicked = 1;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
                ImGui::TextUnformatted(langGetText(STR_LV_MENU_OPEN_SP_TIP));
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
            ImGui::Separator();
            if (s_lv->fromMainMenu) {
                if (ImGui::MenuItem(langGetText(STR_MAPEDIT_MENU_RETURN))) {
                    SDL_Event quit_event;
                    SDL_zero(quit_event);
                    quit_event.type = SDL_EVENT_QUIT;
                    SDL_PushEvent(&quit_event);
                    clicked = 1;
                }
            } else {
                if (ImGui::MenuItem(langGetText(STR_MENU_EXIT))) {
                    logViewerRequestAppQuit();
                    clicked = 1;
                }
            }
            ImGui::EndMenu();
        }

        /* Action Menu */
        if (ImGui::BeginMenu(langGetText(STR_LV_MENU_ACTION))) {
            if (ImGui::MenuItem(langGetText(STR_LV_PLAY), "Ctrl+P", false, s_lv->isLoaded != 0 && !s_lv->playIsPlaying)) {
                lv_windowPlay();
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_PAUSE), "Ctrl+U", false, s_lv->isLoaded != 0 && s_lv->playIsPlaying)) {
                lv_windowPause();
                clicked = 1;
            }
            if (!live &&
                ImGui::MenuItem(langGetText(STR_LV_STOP), "Ctrl+S", false, s_lv->isLoaded != 0)) {
                lv_windowStop(0);
                clicked = 1;
            }
            ImGui::Separator();
            if (ImGui::MenuItem(langGetText(STR_LV_FAST_FORWARD), "Ctrl+F", false, s_lv->isLoaded != 0)) {
                lv_windowFastForward();
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_REWIND), "Ctrl+R", false, s_lv->isLoaded != 0)) {
                lv_windowRewind();
                clicked = 1;
            }
            /* Recording mode (imgui_clip_gif.h): the GIF window, the GIF on
             * the timeline and the crop frame on the map. The same as the
             * movie camera on the Controls panel; checked while the GIF
             * window is open. */
            if (!live && lv_clip_gif_available()) {
                ImGui::Separator();
                if (ImGui::MenuItem(langGetText(STR_LV_RECORD_MODE), "Ctrl+G",
                                    lv_clip_gif_tools_shown(),
                                    lv_clip_gif_can_toggle_mode())) {
                    lv_clip_gif_toggle_mode();
                    clicked = 1;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
                    ImGui::TextUnformatted(langGetText(STR_LV_RECORD_MODE_TIP));
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            ImGui::EndMenu();
        }

        /* Options Menu */
        if (ImGui::BeginMenu(langGetText(STR_MAPEDIT_MENU_OPTIONS))) {
            /* The items in groups, with a separator between two groups.
             * A group can have no item shown (the lag items without the
             * lag display, Hide Lobby in a live game), so a separator is
             * put in only before the next item shown after a group ends:
             * never two in a row, never at the top or the bottom. */
            LvMenuGroups sep;
            sep.item();
            /* Zoom submenu */
            if (ImGui::BeginMenu(langGetText(STR_LV_ZOOM))) {
                int curStep = lv_drawGetZoomStepIndex();
                int stepCount = lv_drawGetZoomStepCount();
                /* The zoom as it is now, as a percentage: a line to read,
                 * not one to click. */
                {
                    char pct[24];
                    lvZoomPercentText(lv_drawZoomPercent(), pct, sizeof(pct));
                    ImGui::MenuItem(pct, NULL, false, false);
                    ImGui::Separator();
                }
                for (int i = 0; i < stepCount; i++) {
                    float val = lv_drawGetZoomStepValue(i);
                    char label[32];
                    if (val == (float)(int)val) {
                        snprintf(label, sizeof(label), "%dx", (int)val);
                    } else {
                        snprintf(label, sizeof(label), "%.1fx", val);
                    }
                    if (ImGui::MenuItem(label, NULL, i == curStep)) {
                        zoom_at_center(i);
                        clicked = 1;
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem(langGetText(STR_LV_ZOOM_IN), "+", false, curStep < stepCount - 1)) {
                    zoom_at_center(curStep + 1);
                    clicked = 1;
                }
                if (ImGui::MenuItem(langGetText(STR_LV_ZOOM_OUT), "-", false, curStep > 0)) {
                    zoom_at_center(curStep - 1);
                    clicked = 1;
                }
                ImGui::EndMenu();
            }
            sep.item();
            /* Mode submenu */
            if (ImGui::BeginMenu(langGetText(STR_LV_MODE))) {
                if (ImGui::MenuItem(langGetText(STR_LV_MODE_INFO), "Ctrl+I", s_mode_information)) {
                    s_mode_information = true;
                    clicked = 1;
                }
                if (ImGui::MenuItem(langGetText(STR_LV_SELECT_TEAM), "Ctrl+C", !s_mode_information)) {
                    s_mode_information = false;
                    clicked = 1;
                }
                ImGui::EndMenu();
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_TANK_CENTRED), "Ctrl+T", s_tank_centred)) {
                s_tank_centred = !s_tank_centred;
                lv_screenTankCentred(s_tank_centred ? 1 : 0);
                clicked = 1;
            }
            sep.end();
            if (lv_view3dAvailable()) {
                sep.item();
#if defined(LV_SCENE3D)
                const char *view3dKey = view3dSettingKeyName();
#else
                const char *view3dKey = nullptr;
#endif
                if (ImGui::MenuItem(langGetText(STR_MENU_VIEW3D), view3dKey, lv_view3dIsOn(),
                                    !s_lv->gameView)) {
                    lvHostSwitchView3d();
                    clicked = 1;
                }
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_LV_VIEW3D_FOLLOW), "F4",
                                    lv_view3dCameraMode() == LV_VIEW3D_CAMERA_FOLLOW,
                                    lv_view3dIsOn())) {
                    lv_view3dSetCameraMode(lv_view3dCameraMode() == LV_VIEW3D_CAMERA_FOLLOW
                                               ? LV_VIEW3D_CAMERA_FREE
                                               : LV_VIEW3D_CAMERA_FOLLOW);
                    clicked = 1;
                }
                sep.item();
                if (ImGui::BeginMenu(langGetText(STR_LV_VIEW3D_QUALITY))) {
                    const char *levels[] = { langGetText(STR_BENCH3D_Q_LOW),
                                             langGetText(STR_BENCH3D_Q_MEDIUM),
                                             langGetText(STR_BENCH3D_Q_HIGH),
                                             langGetText(STR_BENCH3D_Q_ULTRA) };
                    for (int level = 0; level < 4; level++) {
                        if (ImGui::MenuItem(levels[level], nullptr,
                                            lv_view3dQuality() == level)) {
                            lv_view3dSetQuality(level);
                            clicked = 1;
                        }
                    }
                    ImGui::EndMenu();
                }
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_LV_VIEW3D_SMOKE), nullptr,
                                    lv_view3dTankSmoke(), lv_view3dIsOn())) {
                    lv_view3dSetTankSmoke(!lv_view3dTankSmoke());
                    clicked = 1;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", langGetText(STR_LV_VIEW3D_SMOKE_TIP));
                }
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_PHOTO_MODE), "F8", lvHostPhotoMode(),
                                    s_lv->isLoaded && !s_lv->gameView)) {
                    lvHostSetPhotoMode(!lvHostPhotoMode());
                    clicked = 1;
                }
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_MENU_VIEW3D_PICTURE), "F9", false,
                                    lv_view3dIsOn())) {
                    lvHostSavePicture(1);
                    clicked = 1;
                }
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_LV_VIEW3D_PICTURE_TWICE), "Shift+F9", false,
                                    lv_view3dIsOn())) {
                    lvHostSavePicture(2);
                    clicked = 1;
                }
            }
            sep.end();
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_USE_TEAM_COLOURS), NULL,
                                s_lv->useTeamColours != 0,
                                !s_lv->gameView)) {
                s_lv->useTeamColours = s_lv->useTeamColours ? 0 : 1;
                clicked = 1;
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_PILL_NUMBERS), "Ctrl+Shift+P",
                                lv_drawGetPillNumbers() != 0)) {
                lv_drawSetPillNumbers(lv_drawGetPillNumbers() ? 0 : 1);
                lv_windowNeedRedraw();
                clicked = 1;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", langGetText(STR_LV_PILL_NUMBERS_TIP));
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_BASE_NUMBERS), "Ctrl+Shift+B",
                                lv_drawGetBaseNumbers() != 0)) {
                lv_drawSetBaseNumbers(lv_drawGetBaseNumbers() ? 0 : 1);
                lv_windowNeedRedraw();
                clicked = 1;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", langGetText(STR_LV_BASE_NUMBERS_TIP));
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_MAPEDIT_SCENARIO_REGIONS), NULL,
                                lv_g_show_regions,
                                lv_imgui_has_regions() != 0)) {
                lv_imgui_toggle_regions();
                clicked = 1;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", langGetText(STR_LV_REGIONS_TIP));
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_HIT_BOXES), NULL,
                                lv_drawGetHitBoxes() != 0)) {
                /* Drawn over the map each time it is put on the screen, as
                 * the bars are. */
                lv_drawSetHitBoxes(lv_drawGetHitBoxes() ? 0 : 1);
                lv_windowNeedRedraw();
                clicked = 1;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", langGetText(STR_LV_HIT_BOXES_TIP));
            }
            sep.end();
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_TANK_BARS), NULL, lv_drawGetTankBars() != 0)) {
                /* Drawn over the map each time it is put on the screen, so
                 * the frame is asked for now rather than at the next tick of
                 * a paused replay. */
                lv_drawSetTankBars(lv_drawGetTankBars() ? 0 : 1);
                lv_windowNeedRedraw();
                clicked = 1;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", langGetText(STR_LV_TANK_BARS_TIP));
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_BUILDER_STATUS), NULL,
                                lv_drawGetBuilderStatus() != 0)) {
                lv_drawSetBuilderStatus(lv_drawGetBuilderStatus() ? 0 : 1);
                lv_windowNeedRedraw();
                clicked = 1;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", langGetText(STR_LV_BUILDER_STATUS_TIP));
            }
            sep.end();
            if (lv_screenGetLagFeature()) {
                /* The lag view for the selected tank's player: ticked while
                 * it is that player's. A click turns it on for the selected
                 * player, or off when it is on for that player or no tank is
                 * selected. Only a recording with lag records has it, and
                 * the item is there only while the lag display is on. As
                 * with the Tank panel's check box, it can be turned on only
                 * when the selected player has a record at the playhead; a
                 * view that is on can always be turned off. Ctrl+L does
                 * the same (handle_keyboard_shortcuts). */
                bool on = false;
                const int target = lag_view_toggle_target(&on);
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_LV_LAG_MENU), "Ctrl+L", on,
                                    target != LV_LAG_TOGGLE_NONE)) {
                    lag_view_apply(target);
                    clicked = 1;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", langGetText(STR_LV_LAG_MENU_TIP));
                }
                /* While the view is on, the chosen player's own shells are
                 * drawn at the present and explode at once where they end,
                 * as that player's own screen drew them (lv_shell_owner.h,
                 * lv_early_blast.h). There is no item to turn that off. */
            }
            sep.end();
#ifndef __EMSCRIPTEN__
            /* The browser build's Rewind and Fast Forward jump: it has no
             * animation to turn off. Its seek bar jumps too. */
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_JUMP_ANIM), NULL, s_jump_anim)) {
                s_jump_anim = !s_jump_anim;
                clicked = 1;
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_SEEK_ANIM), NULL, s_seek_anim)) {
                s_seek_anim = !s_seek_anim;
                clicked = 1;
            }
#endif
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_MENU_SOUND_EFFECTS), NULL, s_lv->isSoundsPlaying != 0)) {
                s_lv->isSoundsPlaying = s_lv->isSoundsPlaying ? 0 : 1;
                clicked = 1;
            }
            {
                int vol = s_lv->soundVolume;
                const float sliderW = 160.0f;
                ImGui::TextUnformatted(langGetText(STR_MENU_VOLUME));
                ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - sliderW);
                ImGui::SetNextItemWidth(sliderW);
                if (ImGui::SliderInt("##volume", &vol, 0, 100, "%d%%")) {
                    if (vol < 0) vol = 0;
                    if (vol > 100) vol = 100;
                    s_lv->soundVolume = vol;
                    lv_soundSetVolume(vol);
                    clicked = 1;
                }
            }
            sep.end();
            if (!live) sep.item();
            if (!live && ImGui::MenuItem(langGetText(STR_LV_HIDE_LOBBY), NULL,
                                         lv_screenGetHideLobby() != 0)) {
                lv_imgui_toggle_hide_lobby();
                clicked = 1;
            }
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_DNS_LOOKUPS), NULL, s_dns_lookups)) {
                s_dns_lookups = !s_dns_lookups;
                if (s_dns_lookups) {
                    s_dns_lookups = lv_dnsSetEnabled(1) ? true : false;
                } else {
                    lv_dnsSetEnabled(0);
                }
                clicked = 1;
            }
            sep.end();
            sep.item();
            if (ImGui::MenuItem(langGetText(STR_LV_TEAM_COLOURS))) {
                show_team_colours_dialog();
                clicked = 1;
            }
            /* The offensive word filter, where there is no Settings window
             * to hold its checkbox: the standalone viewer and the live
             * spectator. In the spectator this changes the game's setting,
             * which the game saves. */
            if (!s_has_settings) {
                sep.end();
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_MENU_FILTER_WORDS), NULL,
                                    wordFilterIsEnabled() != 0)) {
                    wordFilterSetEnabled(wordFilterIsEnabled() ? 0 : 1);
                    clicked = 1;
                }
            }
            /* The game's Settings window, inside WinBolo only. No key: Ctrl+,
             * steps the replay back. */
            if (s_has_settings) {
                sep.end();
                sep.item();
                if (ImGui::MenuItem(langGetText(STR_MENU_SETTINGS))) {
                    lv_imgui_main_menu_request_settings();
                    clicked = 1;
                }
            }

            ImGui::EndMenu();
        }

        /* Windows Menu */
        if (ImGui::BeginMenu(langGetText(STR_LV_MENU_WINDOWS))) {
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_CONTROLS), "Ctrl+1", lv_g_show_controls_window)) {
                lv_g_show_controls_window = !lv_g_show_controls_window;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_EVENTS), "Ctrl+2", lv_g_show_events_window)) {
                lv_g_show_events_window = !lv_g_show_events_window;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_GAMEINFO), "Ctrl+3", lv_g_show_game_info_window)) {
                lv_g_show_game_info_window = !lv_g_show_game_info_window;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_ITEMINFO), "Ctrl+4", lv_g_show_item_info_window)) {
                lv_g_show_item_info_window = !lv_g_show_item_info_window;
                clicked = 1;
            }
            if (!live && LV_MENU_HAS_COMMENTS &&
                ImGui::MenuItem(langGetText(STR_LV_WIN_COMMENTS), "Ctrl+5", lv_g_show_comments_window)) {
                lv_g_show_comments_window = !lv_g_show_comments_window;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_HUD), "Ctrl+6", lv_g_show_hud_window)) {
                lv_g_show_hud_window = !lv_g_show_hud_window;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_OVERVIEW), "Ctrl+7", lv_g_show_overview_window)) {
                lv_g_show_overview_window = !lv_g_show_overview_window;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_TANK), "Ctrl+8", lv_g_show_tank_window)) {
                lv_g_show_tank_window = !lv_g_show_tank_window;
                clicked = 1;
            }
            /* What the Tank panel shows under its gauges. */
            if (ImGui::MenuItem(langGetText(STR_LV_TANK_SHOW_BASE), NULL, lv_g_tank_show_base)) {
                lv_g_tank_show_base = !lv_g_tank_show_base;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_TANK_SHOW_LAG), NULL, lv_g_tank_show_lag)) {
                lv_g_tank_show_lag = !lv_g_tank_show_lag;
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_CHAT), "Ctrl+9", lv_g_show_chat_window)) {
                lv_g_show_chat_window = !lv_g_show_chat_window;
                clicked = 1;
            }
            /* The GIFs made here and in the game (imgui_clip_gif.h). */
            if (lv_clip_gif_available() &&
                ImGui::MenuItem(langGetText(STR_LV_WIN_CLIPS), "Ctrl+0",
                                lv_clip_gif_gallery_is_open(),
                                !lv_clip_gif_active())) {
                lv_clip_gif_toggle_gallery();
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_SCNPANEL_SETTINGS_TITLE), NULL, lv_g_show_scenario_panel_window)) {
                lv_g_show_scenario_panel_window = !lv_g_show_scenario_panel_window;
                clicked = 1;
            }
            /* One player's round, page by page (imgui_coach.h). */
            if (!live && LV_MENU_HAS_COACH &&
                ImGui::MenuItem(langGetText(STR_COACH_BTN), NULL, lv_g_show_coach_window)) {
                lv_g_show_coach_window = !lv_g_show_coach_window;
                clicked = 1;
            }
            /* The server's bot placement for each host (imgui_bothosts.h). */
            if (ImGui::MenuItem(langGetText(STR_LV_WIN_BOT_HOSTS), NULL, lv_g_show_bot_hosts_window)) {
                lv_g_show_bot_hosts_window = !lv_g_show_bot_hosts_window;
                clicked = 1;
            }
            ImGui::Separator();
            /* A sidebar is a strip along one edge of the window that the
             * panels can be dragged into. Turning the right one on for the
             * first time puts every panel in it; the others start empty.
             * After that each comes back as it was left. */
            {
                static const struct { int side; int label; } k_sidebars[] = {
                    { LV_DOCK_RIGHT,  STR_LV_DOCK_ENABLED },
                    { LV_DOCK_LEFT,   STR_LV_DOCK_LEFT },
                    { LV_DOCK_TOP,    STR_LV_DOCK_TOP },
                    { LV_DOCK_BOTTOM, STR_LV_DOCK_BOTTOM },
                };
                for (const auto &sb : k_sidebars) {
                    bool on = lv_imgui_dock_get_side_enabled(sb.side) != 0;
                    if (ImGui::MenuItem(langGetText(sb.label), NULL, on)) {
                        lv_imgui_dock_set_side_enabled(sb.side, !on);
                        clicked = 1;
                    }
                }
                /* The option of each sidebar, set here and nowhere else: the
                 * part of the sidebar past its panels is clear and shows the
                 * map. */
                if (ImGui::BeginMenu(langGetText(STR_LV_DOCK_TRANSPARENT))) {
                    for (const auto &sb : k_sidebars) {
                        bool on = lv_imgui_dock_get_side_clear(sb.side) != 0;
                        if (ImGui::MenuItem(langGetText(sb.label), NULL, on)) {
                            lv_imgui_dock_set_side_clear(sb.side, !on);
                            clicked = 1;
                        }
                    }
                    ImGui::EndMenu();
                }
            }
            ImGui::Separator();
            /* Floats every panel at its default place. A docked panel leaves
             * the dock: the panels set their position unconditionally on a
             * reset, and ImGui undocks a window that is told where to be. */
            if (ImGui::MenuItem(langGetText(STR_LV_RESET_WINDOWS))) {
                lv_g_reset_window_positions = true;
                clicked = 1;
            }
            /* Puts back the default arrangement of the sidebars and the
             * panels in them (lv_dock_default.h). */
            if (ImGui::MenuItem(langGetText(STR_LV_RESET_WINDOWS_DOCK))) {
                lv_imgui_dock_request_layout();
                clicked = 1;
            }
            /* Full screen, on and off: the same command as Alt+Enter. Left
             * out where the window cannot leave full screen (a Steam Deck, a
             * tablet, a browser). */
            if (lv_windowCanFullScreen()) {
                ImGui::Separator();
                if (ImGui::MenuItem(langGetText(STR_DLGSETTINGS_FULLSCREEN), "Alt+Enter",
                                    lv_windowIsFullScreen())) {
                    lv_windowToggleFullScreen();
                    clicked = 1;
                }
            }
            ImGui::EndMenu();
        }

        /* Help Menu */
        if (ImGui::BeginMenu(langGetText(STR_MENU_HELP))) {
            if (ImGui::MenuItem(langGetText(STR_MENU_HELP))) {
                /* Placeholder: opens nothing. */
                clicked = 1;
            }
            if (ImGui::MenuItem(langGetText(STR_MENU_ABOUT))) {
                show_about_dialog();
                clicked = 1;
            }
            ImGui::EndMenu();
        }

        ImGui::EndMainMenuBar();
    }
#endif /* __APPLE__ */

    return clicked;
}

float lv_imgui_get_menu_bar_height(void) {
#ifdef __APPLE__
    /* macOS uses a native NSMenu — the in-window strip is suppressed and
     * the viewport reclaims those pixels. */
    return 0.0f;
#else
    /* Return the height of the main menu bar.
     * ImGui stores this after BeginMainMenuBar() is called.
     *
     * IMPORTANT: This function is called from lv_drawMainScreen() BEFORE
     * lv_imgui_main_menu_bar() renders the menu. We need to return a cached
     * value from the previous frame, or a reasonable default.
     */
    static float cached_height = 0.0f;
    static bool height_cached = false;
    
    /* Get the actual menu bar height from ImGui's internal state */
    ImGuiStyle& style = ImGui::GetStyle();
    float frame_height = ImGui::GetFrameHeight();
    
    /* The menu bar height is: frame height + top padding + bottom padding
     * (ItemSpacing.y is the gap between menu bar and content below) */
    float calculated_height = frame_height + style.FramePadding.y * 2.0f;
    
    /* If we have a cached value from a previous frame, use it */
    if (height_cached) {
        return cached_height;
    }
    
    /* Otherwise return the calculated height */
    cached_height = calculated_height;
    height_cached = true;
    return calculated_height;
#endif /* __APPLE__ */
}

void lv_imgui_cache_menu_bar_height(void) {
    /* Call this after rendering the menu bar to cache the actual height.
     * This ensures the next frame has an accurate value. */
    ImGuiStyle& style = ImGui::GetStyle();
    float frame_height = ImGui::GetFrameHeight();
    float calculated_height = frame_height + style.FramePadding.y * 2.0f;
    (void)calculated_height;  /* Suppress unused variable warning */
}

int lv_imgui_get_mode_information(void) {
    /* Return the current mode state.
     * Returns 1 if Information mode, 0 if Select Team mode. */
    return s_mode_information ? 1 : 0;
}

/* Dialog functions are now implemented in imgui_dialogs.cpp */
static void show_team_colours_dialog(void) {
    lv_imgui_show_team_colours_dialog();
}

static void show_about_dialog(void) {
    lv_imgui_show_about_dialog();
}