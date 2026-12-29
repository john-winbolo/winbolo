/*
 * imgui_main_menu.h - ImGui main menu bar for Log Viewer
 *
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef IMGUI_MAIN_MENU_H
#define IMGUI_MAIN_MENU_H

#include <stdbool.h>

struct LogViewerState;

#ifdef __cplusplus
extern "C" {
#endif

/* Window visibility flags - accessible from other modules */
extern bool lv_g_show_controls_window;
extern bool lv_g_show_game_info_window;
extern bool lv_g_show_events_window;
extern bool lv_g_show_item_info_window;
extern bool lv_g_show_comments_window;
extern bool lv_g_show_scenario_panel_window;
extern bool lv_g_show_hud_window;
extern bool lv_g_show_overview_window;
extern bool lv_g_show_tank_window;
/* Whether the Tank panel shows the near base's row and the lag section. */
extern bool lv_g_tank_show_base;
extern bool lv_g_tank_show_lag;
extern bool lv_g_show_chat_window;
extern bool lv_g_show_bot_hosts_window;
extern bool lv_g_show_coach_window;
extern bool lv_g_reset_window_positions;

/* Whether the map outlines the regions the recording's scripts.json
   declares. Read by the overview and the game view each frame. */
extern bool lv_g_show_regions;

/* Render the main menu bar
 * Returns true if any menu item was clicked */
int lv_imgui_main_menu_bar(void);

/* Initialize menu state from preferences */
void lv_imgui_main_menu_init(struct LogViewerState *lv);

/* The standalone viewer's defaults for the options a user never set: the
 * Comments panel shown, Item Information hidden, Tank Bars and Tank Builder
 * Status on, and every kind of event on the Controls panel's slider. Call
 * after lv_imgui_main_menu_init and lv_imgui_controls_init. The spectator,
 * which shares the preferences, does not call it and keeps the old ones. */
void lv_imgui_main_menu_standalone_defaults(void);

/* Save menu state to preferences */
void lv_imgui_main_menu_save(void);

/* Get the height of the main menu bar in pixels.
 * Returns 0.0f if menu bar hasn't been rendered yet. */
float lv_imgui_get_menu_bar_height(void);

/* Cache the menu bar height after rendering.
 * Call this after lv_imgui_main_menu_bar() to ensure accurate height. */
void lv_imgui_cache_menu_bar_height(void);

/* Get the current mode state.
 * Returns true if Information mode, false if Select Team mode. */
int lv_imgui_get_mode_information(void);

/* Mutators / accessors used by the macOS native menu shim. The in-window
 * ImGui menu owns this state today; the native menu needs to read and
 * flip the same flags so checkmarks and behaviour stay aligned. */
void lv_imgui_set_mode_information(int isInformation);
int  lv_imgui_get_tank_centred(void);
void lv_imgui_toggle_tank_centred(void);
void lv_imgui_set_tank_centred(int on);
/* 1 when Options > Animate Rewind and Fast Forward is ticked. */
int  lv_imgui_get_jump_anim(void);
void lv_imgui_toggle_jump_anim(void);
/* 1 when Options > Animate Seek is ticked (lv_windowSeekToMs). */
int  lv_imgui_get_seek_anim(void);
void lv_imgui_toggle_seek_anim(void);
void lv_imgui_toggle_hide_lobby(void);
/* Whether the loaded recording declares any region, which is when the
   Regions item is enabled; and the item's flip, which repaints the map. */
int  lv_imgui_has_regions(void);
void lv_imgui_toggle_regions(void);
int  lv_imgui_get_dns_lookups(void);
void lv_imgui_toggle_dns_lookups(void);

/* Settings... in the menus, which opens the host's settings window. Shown
 * only while the host has one: logViewerRun turns it on when WinBolo has
 * given it a settings window (logViewerSetSettingsHandler) and off again on
 * the way out. A pick is only noted here; the host takes it once the frame
 * is drawn and opens the window outside the viewer's ImGui context. */
void lv_imgui_main_menu_set_has_settings(bool on);
bool lv_imgui_main_menu_has_settings(void);
void lv_imgui_main_menu_request_settings(void);
/* The pick, if one was made since the last call; cleared by the call. */
bool lv_imgui_main_menu_take_settings_request(void);

/* Wrappers around static helpers in imgui_main_menu.cpp that the macOS
 * shim needs to invoke. zoom_at_center centres the zoom on the current
 * window. lv_imgui_open_wbn_browser blocks until the modal closes;
 * reused by the compact-mode popup menu so it shares the desktop File
 * menu flow. */
void lv_imgui_zoom_at_center(int stepIndex);
/* The zoom of the map as a percentage, written on the map for a moment
 * after it changes. Call it once a frame, before the frame is rendered. */
void lv_imgui_zoom_label(void);
void lv_imgui_open_wbn_browser(void);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_MAIN_MENU_H */