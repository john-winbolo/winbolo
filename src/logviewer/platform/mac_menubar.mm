/* SPDX-License-Identifier: GPL-3.0-or-later */
#import <Cocoa/Cocoa.h>

#include <SDL3/SDL.h>

#include "mac_menubar.h"
#include "../../gui/lang.h"

extern "C" {
#include "../logviewer.h"
#include "../sound.h"
#include "../draw.h"
#include "../dns.h"
#include "../imgui/imgui_main_menu.h"
#include "../imgui/imgui_dock.h"
#include "../imgui/imgui_dialogs.h"
#include "../lv_dock_fit.h"
#include "../imgui/imgui_clip_gif.h"
void lv_windowOpenFile(char *cmdLine);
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
bool lv_screenSpecIsLiveMode(void);
}

#define LANG_STR(id) ([NSString stringWithUTF8String:langGetText(id)])

@class LVMenuBridge;
static LVMenuBridge       *s_lv_bridge          = nil;
static NSMenu             *s_lv_savedMainMenu   = nil;
static LogViewerState     *s_lv_state           = NULL;
/* When embedded, we detach the host's app-menu submenu (NSMenu can't be
 * the submenu of two NSMenuItems at once) and reattach it on uninstall.
 * Both pointers are non-nil iff a detach occurred. */
static NSMenuItem         *s_lv_hostAppItem     = nil;
static NSMenu             *s_lv_hostAppSubmenu  = nil;
/* The app menu's Preferences item while the viewer is up inside WinBolo
 * (lv_imgui_main_menu_has_settings). Taken over from the host: the item plus
 * the target, action and key to hand back. Added by the viewer: the item
 * alone, removed again by uninstall. */
static NSMenuItem         *s_lv_prefsItem       = nil;
static id                  s_lv_prefsHostTarget = nil;
static SEL                 s_lv_prefsHostAction = NULL;
/* As UTF-8, so no NSString is kept past the item's own copy of it. */
static char                s_lv_prefsHostKey[16] = "";
static NSEventModifierFlags s_lv_prefsHostMods  = 0;
static BOOL                s_lv_prefsAdded      = NO;

/* Cached references walked by lv_mac_menubar_refresh(). Submenus cache
 * the NSMenu so refresh can iterate items by tag. */
static NSMenuItem *s_lv_openWbnItem    = nil;
static NSMenuItem *s_lv_openItem       = nil;
static NSMenuItem *s_lv_saveMapItem    = nil;
static NSMenuItem *s_lv_saveLogItem    = nil;
static NSMenuItem *s_lv_openSpItem     = nil;
static NSMenuItem *s_lv_returnItem     = nil;   /* embedded only: File > Return to Main Menu */
static NSMenuItem *s_lv_fileSepItem    = nil;   /* embedded only: the line above Return */
static NSMenuItem *s_lv_leaveItem      = nil;   /* a live feed only: File > Leave spectating */
static NSMenuItem *s_lv_playItem       = nil;
static NSMenuItem *s_lv_pauseItem      = nil;
static NSMenuItem *s_lv_stopItem       = nil;
static NSMenuItem *s_lv_fastForwardItem = nil;
static NSMenuItem *s_lv_rewindItem     = nil;
static NSMenuItem *s_lv_gifSepItem     = nil;   /* the line over Recording Mode */
static NSMenuItem *s_lv_recordModeItem = nil;
static NSMenu     *s_lv_zoomMenu       = nil;
static NSMenuItem *s_lv_zoomInItem     = nil;
static NSMenuItem *s_lv_zoomOutItem    = nil;
static NSMenuItem *s_lv_modeInfoItem   = nil;
static NSMenuItem *s_lv_modeSelectItem = nil;
static NSMenuItem *s_lv_useTeamColoursItem = nil;
static NSMenuItem *s_lv_tankCentredItem    = nil;
static NSMenuItem *s_lv_hideLobbyItem      = nil;
static NSMenuItem *s_lv_regionsItem        = nil;
static NSMenuItem *s_lv_tankBarsItem       = nil;
static NSMenuItem *s_lv_builderStatusItem  = nil;
static NSMenuItem *s_lv_pillNumbersItem    = nil;
static NSMenuItem *s_lv_baseNumbersItem    = nil;
static NSMenuItem *s_lv_hitBoxesItem       = nil;
static NSMenuItem *s_lv_jumpAnimItem       = nil;
static NSMenuItem *s_lv_seekAnimItem       = nil;
static NSMenuItem *s_lv_soundEffectsItem   = nil;
static NSMenu     *s_lv_volumeMenu         = nil;
static NSMenuItem *s_lv_dnsLookupsItem     = nil;
static NSMenuItem *s_lv_winControlsItem    = nil;
static NSMenuItem *s_lv_winEventsItem      = nil;
static NSMenuItem *s_lv_winGameInfoItem    = nil;
static NSMenuItem *s_lv_winItemInfoItem    = nil;
static NSMenuItem *s_lv_winCommentsItem    = nil;
static NSMenuItem *s_lv_winHudItem         = nil;
static NSMenuItem *s_lv_winOverviewItem    = nil;
static NSMenuItem *s_lv_winTankItem        = nil;
static NSMenuItem *s_lv_tankBaseItem       = nil;
static NSMenuItem *s_lv_tankLagItem        = nil;
static NSMenuItem *s_lv_winChatItem        = nil;
static NSMenuItem *s_lv_winBotHostsItem    = nil;
static NSMenuItem *s_lv_winCoachItem       = nil;
static NSMenuItem *s_lv_winClipsItem       = nil;
static NSMenuItem *s_lv_winScnPanelItem    = nil;
static NSMenuItem *s_lv_dockEnabledItem    = nil;
static NSMenuItem *s_lv_dockLeftItem       = nil;
static NSMenuItem *s_lv_dockTopItem        = nil;
static NSMenuItem *s_lv_dockBottomItem     = nil;
static NSMenu     *s_lv_dockClearMenu      = nil;
static NSMenuItem *s_lv_resetIntoDockItem  = nil;
static NSMenuItem *s_lv_fullScreenItem     = nil;

static int s_lv_zoomStepsBuilt = -1;   /* Zoom submenu's per-step items rebuilt on count change. */


@interface LVMenuBridge : NSObject
- (void)onQuit:(id)sender;
- (void)onAbout:(id)sender;
- (void)onOpenWbn:(id)sender;
- (void)onOpenFile:(id)sender;
- (void)onSaveMap:(id)sender;
- (void)onSaveLog:(id)sender;
- (void)onOpenSinglePlayer:(id)sender;
- (void)onReturn:(id)sender;
- (void)onLeaveSpectating:(id)sender;
- (void)onPlay:(id)sender;
- (void)onPause:(id)sender;
- (void)onStop:(id)sender;
- (void)onFastForward:(id)sender;
- (void)onRewind:(id)sender;
- (void)onRecordMode:(id)sender;
- (void)onZoomStep:(id)sender;
- (void)onZoomIn:(id)sender;
- (void)onZoomOut:(id)sender;
- (void)onModeInfo:(id)sender;
- (void)onModeSelectTeam:(id)sender;
- (void)onToggleUseTeamColours:(id)sender;
- (void)onToggleTankCentred:(id)sender;
- (void)onToggleHideLobby:(id)sender;
- (void)onToggleRegions:(id)sender;
- (void)onToggleTankBars:(id)sender;
- (void)onToggleBuilderStatus:(id)sender;
- (void)onTogglePillNumbers:(id)sender;
- (void)onToggleBaseNumbers:(id)sender;
- (void)onToggleHitBoxes:(id)sender;
- (void)onToggleJumpAnim:(id)sender;
- (void)onToggleSeekAnim:(id)sender;
- (void)onToggleSoundEffects:(id)sender;
- (void)onSetSoundVolume:(id)sender;
- (void)onToggleDnsLookups:(id)sender;
- (void)onTeamColoursDialog:(id)sender;
- (void)onSettings:(id)sender;
- (void)onToggleControls:(id)sender;
- (void)onToggleEvents:(id)sender;
- (void)onToggleGameInfo:(id)sender;
- (void)onToggleItemInfo:(id)sender;
- (void)onToggleComments:(id)sender;
- (void)onToggleHud:(id)sender;
- (void)onToggleOverview:(id)sender;
- (void)onToggleTank:(id)sender;
- (void)onToggleChat:(id)sender;
- (void)onToggleBotHosts:(id)sender;
- (void)onToggleCoach:(id)sender;
- (void)onToggleClips:(id)sender;
- (void)onToggleScenarioPanel:(id)sender;
- (void)onToggleDockEnabled:(id)sender;
- (void)onToggleDockLeft:(id)sender;
- (void)onToggleDockTop:(id)sender;
- (void)onToggleDockBottom:(id)sender;
- (void)onToggleDockClear:(id)sender;
- (void)onResetWindows:(id)sender;
- (void)onToggleFullScreen:(id)sender;
- (void)onResetWindowsIntoDock:(id)sender;
- (void)onHelp:(id)sender;
@end

@implementation LVMenuBridge
- (void)onQuit:(id)sender { (void)sender; logViewerRequestAppQuit(); }
- (void)onAbout:(id)sender { (void)sender; lv_imgui_show_about_dialog(); }
- (void)onOpenWbn:(id)sender { (void)sender; lv_imgui_open_wbn_browser(); }
- (void)onOpenFile:(id)sender {
    (void)sender;
    /* None of the log's actions while a GIF is made: the GIF is the log as
     * it plays, and the in-window menus and keys refuse them too. */
    if (lv_clip_gif_active()) return;
    lv_windowOpenFile(NULL);
}
- (void)onSaveMap:(id)sender {
    (void)sender;
    if (s_lv_state && s_lv_state->isLoaded) lv_windowSaveMap();
}
- (void)onSaveLog:(id)sender {
    (void)sender;
    if (lv_windowCanSaveLog()) lv_windowSaveLog();
}
- (void)onOpenSinglePlayer:(id)sender {
    (void)sender;
    if (lv_windowCanOpenSinglePlayer()) lv_windowOpenSinglePlayer();
}
/* A live feed is left only after the user says yes, as Esc does. Return is
 * hidden there; this is in case its key still reaches it. */
- (void)onReturn:(id)sender {
    (void)sender;
    if (lv_screenSpecIsLiveMode()) {
        lv_imgui_spectator_leave_request();
    } else {
        logViewerRequestReturn();
    }
}
- (void)onLeaveSpectating:(id)sender {
    (void)sender;
    if (lv_screenSpecIsLiveMode()) lv_imgui_spectator_leave_request();
}
- (void)onPlay:(id)sender {
    (void)sender;
    if (lv_clip_gif_active()) return;
    if (s_lv_state && s_lv_state->isLoaded && !s_lv_state->playIsPlaying) lv_windowPlay();
}
- (void)onPause:(id)sender {
    (void)sender;
    if (lv_clip_gif_active()) return;
    if (s_lv_state && s_lv_state->isLoaded && s_lv_state->playIsPlaying) lv_windowPause();
}
- (void)onStop:(id)sender {
    (void)sender;
    /* A live feed has no Stop (the item is hidden there). */
    if (lv_screenSpecIsLiveMode()) return;
    if (lv_clip_gif_active()) return;
    if (s_lv_state && s_lv_state->isLoaded) lv_windowStop(0);
}
- (void)onFastForward:(id)sender {
    (void)sender;
    if (lv_clip_gif_active()) return;
    if (s_lv_state && s_lv_state->isLoaded) lv_windowFastForward();
}
- (void)onRewind:(id)sender {
    (void)sender;
    if (lv_clip_gif_active()) return;
    if (s_lv_state && s_lv_state->isLoaded) lv_windowRewind();
}
- (void)onRecordMode:(id)sender {
    (void)sender;
    if (lv_clip_gif_active()) return;
    lv_clip_gif_toggle_mode();
}
- (void)onZoomStep:(id)sender {
    NSMenuItem *item = (NSMenuItem *)sender;
    lv_imgui_zoom_at_center((int)[item tag]);
}
- (void)onZoomIn:(id)sender {
    (void)sender;
    lv_imgui_zoom_at_center(lv_drawGetZoomStepIndex() + 1);
}
- (void)onZoomOut:(id)sender {
    (void)sender;
    lv_imgui_zoom_at_center(lv_drawGetZoomStepIndex() - 1);
}
- (void)onModeInfo:(id)sender { (void)sender; lv_imgui_set_mode_information(1); }
- (void)onModeSelectTeam:(id)sender { (void)sender; lv_imgui_set_mode_information(0); }
- (void)onToggleUseTeamColours:(id)sender {
    (void)sender;
    if (s_lv_state && !s_lv_state->gameView) {
        s_lv_state->useTeamColours = s_lv_state->useTeamColours ? false : true;
    }
}
- (void)onToggleTankCentred:(id)sender { (void)sender; lv_imgui_toggle_tank_centred(); }
- (void)onToggleHideLobby:(id)sender {
    (void)sender;
    /* A live feed has no lobby to hide (the item is hidden there). */
    if (!lv_screenSpecIsLiveMode()) lv_imgui_toggle_hide_lobby();
}
- (void)onToggleRegions:(id)sender {
    (void)sender;
    if (lv_imgui_has_regions()) lv_imgui_toggle_regions();
}
- (void)onToggleTankBars:(id)sender {
    (void)sender;
    /* As the in-window menu does: the bars are drawn over the map each time
     * it is put on the screen, so the frame is asked for now. */
    lv_drawSetTankBars(lv_drawGetTankBars() ? 0 : 1);
    lv_windowNeedRedraw();
}
- (void)onToggleBuilderStatus:(id)sender {
    (void)sender;
    lv_drawSetBuilderStatus(lv_drawGetBuilderStatus() ? 0 : 1);
    lv_windowNeedRedraw();
}
- (void)onTogglePillNumbers:(id)sender {
    (void)sender;
    lv_drawSetPillNumbers(lv_drawGetPillNumbers() ? 0 : 1);
    lv_windowNeedRedraw();
}
- (void)onToggleBaseNumbers:(id)sender {
    (void)sender;
    lv_drawSetBaseNumbers(lv_drawGetBaseNumbers() ? 0 : 1);
    lv_windowNeedRedraw();
}
- (void)onToggleHitBoxes:(id)sender {
    (void)sender;
    lv_drawSetHitBoxes(lv_drawGetHitBoxes() ? 0 : 1);
    lv_windowNeedRedraw();
}
- (void)onToggleJumpAnim:(id)sender { (void)sender; lv_imgui_toggle_jump_anim(); }
- (void)onToggleSeekAnim:(id)sender { (void)sender; lv_imgui_toggle_seek_anim(); }
- (void)onToggleSoundEffects:(id)sender {
    (void)sender;
    if (s_lv_state) s_lv_state->isSoundsPlaying = s_lv_state->isSoundsPlaying ? false : true;
}
- (void)onSetSoundVolume:(id)sender {
    NSMenuItem *item = (NSMenuItem *)sender;
    int pct = (int)[item tag];
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (s_lv_state) s_lv_state->soundVolume = pct;
    lv_soundSetVolume(pct);
}
- (void)onToggleDnsLookups:(id)sender { (void)sender; lv_imgui_toggle_dns_lookups(); }
- (void)onTeamColoursDialog:(id)sender { (void)sender; lv_imgui_show_team_colours_dialog(); }
/* Noted only; the viewer's loop opens the window between frames. */
- (void)onSettings:(id)sender { (void)sender; lv_imgui_main_menu_request_settings(); }
- (void)onToggleControls:(id)sender { (void)sender; lv_g_show_controls_window = !lv_g_show_controls_window; }
- (void)onToggleEvents:(id)sender { (void)sender; lv_g_show_events_window = !lv_g_show_events_window; }
- (void)onToggleGameInfo:(id)sender { (void)sender; lv_g_show_game_info_window = !lv_g_show_game_info_window; }
- (void)onToggleItemInfo:(id)sender { (void)sender; lv_g_show_item_info_window = !lv_g_show_item_info_window; }
- (void)onToggleComments:(id)sender {
    (void)sender;
    /* A live feed has no Comments panel (the item is hidden there). */
    if (!lv_screenSpecIsLiveMode()) lv_g_show_comments_window = !lv_g_show_comments_window;
}
- (void)onToggleHud:(id)sender { (void)sender; lv_g_show_hud_window = !lv_g_show_hud_window; }
- (void)onToggleOverview:(id)sender { (void)sender; lv_g_show_overview_window = !lv_g_show_overview_window; }
- (void)onToggleTank:(id)sender { (void)sender; lv_g_show_tank_window = !lv_g_show_tank_window; }
- (void)onToggleTankBase:(id)sender { (void)sender; lv_g_tank_show_base = !lv_g_tank_show_base; }
- (void)onToggleTankLag:(id)sender { (void)sender; lv_g_tank_show_lag = !lv_g_tank_show_lag; }
- (void)onToggleChat:(id)sender { (void)sender; lv_g_show_chat_window = !lv_g_show_chat_window; }
- (void)onToggleBotHosts:(id)sender { (void)sender; lv_g_show_bot_hosts_window = !lv_g_show_bot_hosts_window; }
- (void)onToggleCoach:(id)sender {
    (void)sender;
    /* A live feed has no Post-Game Coach panel (the item is hidden there). */
    if (!lv_screenSpecIsLiveMode()) lv_g_show_coach_window = !lv_g_show_coach_window;
}
- (void)onToggleClips:(id)sender {
    (void)sender;
    /* Not while a GIF is made: its progress window is over everything. */
    if (!lv_clip_gif_active()) lv_clip_gif_toggle_gallery();
}
- (void)onToggleScenarioPanel:(id)sender { (void)sender; lv_g_show_scenario_panel_window = !lv_g_show_scenario_panel_window; }
- (void)onToggleDockEnabled:(id)sender { (void)sender; lv_imgui_dock_set_enabled(!lv_imgui_dock_get_enabled()); }
- (void)onToggleDockLeft:(id)sender { (void)sender; lv_imgui_dock_set_side_enabled(LV_DOCK_LEFT, !lv_imgui_dock_get_side_enabled(LV_DOCK_LEFT)); }
- (void)onToggleDockTop:(id)sender { (void)sender; lv_imgui_dock_set_side_enabled(LV_DOCK_TOP, !lv_imgui_dock_get_side_enabled(LV_DOCK_TOP)); }
- (void)onToggleDockBottom:(id)sender { (void)sender; lv_imgui_dock_set_side_enabled(LV_DOCK_BOTTOM, !lv_imgui_dock_get_side_enabled(LV_DOCK_BOTTOM)); }
/* Window > Make Unused Sidebar Portions Transparent > <side>: the item's tag
 * is the side. */
- (void)onToggleDockClear:(id)sender {
    int side = (int)[(NSMenuItem *)sender tag];
    lv_imgui_dock_set_side_clear(side, !lv_imgui_dock_get_side_clear(side));
}
- (void)onResetWindows:(id)sender { (void)sender; lv_g_reset_window_positions = true; }
- (void)onToggleFullScreen:(id)sender { (void)sender; lv_windowToggleFullScreen(); }
- (void)onResetWindowsIntoDock:(id)sender { (void)sender; lv_imgui_dock_request_layout(); }
- (void)onHelp:(id)sender { (void)sender; /* Help is a placeholder */ }
@end

/* Build the standalone Log Viewer application menu. The first NSMenuItem
 * AppKit shows in the menu bar takes its title from the running app's
 * bundle name (Log Viewer.app), so an empty title here is correct. */
static void lv_buildStandaloneAppMenu(NSMenu *mainMenu) {
    NSMenuItem *appItem = [mainMenu addItemWithTitle:@"" action:nil keyEquivalent:@""];
    NSMenu *appMenu = [[NSMenu alloc] initWithTitle:@""];
    [appItem setSubmenu:appMenu];

    NSMenuItem *aboutItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_ABOUT_LV)
        action:@selector(onAbout:)
        keyEquivalent:@""];
    [aboutItem setTarget:s_lv_bridge];
    [appMenu addItem:aboutItem];

    [appMenu addItem:[NSMenuItem separatorItem]];

    NSMenu *servicesMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_MENU_SERVICES)];
    NSMenuItem *servicesItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_SERVICES) action:nil keyEquivalent:@""];
    [servicesItem setSubmenu:servicesMenu];
    [appMenu addItem:servicesItem];
    [NSApp setServicesMenu:servicesMenu];

    [appMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *hideItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_HIDE_LV)
        action:@selector(hide:)
        keyEquivalent:@"h"];
    [appMenu addItem:hideItem];

    NSMenuItem *hideOthersItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_HIDE_OTHERS)
        action:@selector(hideOtherApplications:)
        keyEquivalent:@"h"];
    [hideOthersItem setKeyEquivalentModifierMask:NSEventModifierFlagOption | NSEventModifierFlagCommand];
    [appMenu addItem:hideOthersItem];

    NSMenuItem *showAllItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_SHOW_ALL)
        action:@selector(unhideAllApplications:)
        keyEquivalent:@""];
    [appMenu addItem:showAllItem];

    [appMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *quitItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_QUIT_LV)
        action:@selector(onQuit:)
        keyEquivalent:@"q"];
    [quitItem setTarget:s_lv_bridge];
    [appMenu addItem:quitItem];
}

/* Reuse the host's app menu in embedded mode by temporarily moving its
 * submenu into our new mainMenu. AppKit enforces a 1:1 NSMenuItem ↔
 * submenu binding (-setSubmenu: throws if the menu already has a
 * supermenu), so we detach from the host's first item first and stash
 * both pointers for restore. */
static void lv_reuseHostAppMenu(NSMenu *mainMenu, NSMenu *hostMain) {
    NSMenuItem *appItem = [mainMenu addItemWithTitle:@"" action:nil keyEquivalent:@""];
    NSMenuItem *hostApp = (hostMain && [hostMain numberOfItems] > 0) ? [hostMain itemAtIndex:0] : nil;
    NSMenu *hostAppSub = [hostApp submenu];
    if (hostApp && hostAppSub) {
        [hostApp setSubmenu:nil];
        [appItem setSubmenu:hostAppSub];
        s_lv_hostAppItem    = hostApp;
        s_lv_hostAppSubmenu = hostAppSub;
    } else {
        /* Defensive: host had no app menu (shouldn't happen since AppKit
         * always reserves slot 0). Build an empty submenu so AppKit has
         * something to attach the bundle title to. */
        [appItem setSubmenu:[[NSMenu alloc] initWithTitle:@""]];
    }
}

/* Point the app menu's Preferences item at the viewer, as the map editor
 * does (me_attachSettingsItem). WinBolo's own item (onPreferences:) opens the
 * in-game settings overlay, which the viewer does not draw, so it is taken
 * over for the viewer's run. Before a game has started WinBolo's menu bar is
 * not installed yet and the app menu is SDL's, which has no such item, so one
 * is added. No key either way, as in the in-window menus; the host's Cmd+,
 * goes back on its item with the rest. */
static void lv_attachSettingsItem(NSMenu *appMenu) {
    if (appMenu == nil) return;
    for (NSMenuItem *it in [appMenu itemArray]) {
        if ([it action] == NSSelectorFromString(@"onPreferences:")) {
            s_lv_prefsItem       = it;
            s_lv_prefsHostTarget = [it target];
            s_lv_prefsHostAction = [it action];
            SDL_strlcpy(s_lv_prefsHostKey,
                        [[it keyEquivalent] UTF8String] ? [[it keyEquivalent] UTF8String] : "",
                        sizeof(s_lv_prefsHostKey));
            s_lv_prefsHostMods   = [it keyEquivalentModifierMask];
            s_lv_prefsAdded      = NO;
            [it setTarget:s_lv_bridge];
            [it setAction:@selector(onSettings:)];
            [it setKeyEquivalent:@""];
            return;
        }
    }
    NSMenuItem *prefsItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_PREFERENCES)
        action:@selector(onSettings:)
        keyEquivalent:@""];
    [prefsItem setTarget:s_lv_bridge];
    /* After About when there is one, as in WinBolo's own app menu. */
    NSInteger at = ([appMenu numberOfItems] > 0) ? 1 : 0;
    [appMenu insertItem:prefsItem atIndex:at];
    s_lv_prefsItem  = prefsItem;
    s_lv_prefsAdded = YES;
}

static void lv_detachSettingsItem(void) {
    if (s_lv_prefsItem == nil) return;
    if (s_lv_prefsAdded) {
        [[s_lv_prefsItem menu] removeItem:s_lv_prefsItem];
    } else {
        [s_lv_prefsItem setTarget:s_lv_prefsHostTarget];
        [s_lv_prefsItem setAction:s_lv_prefsHostAction];
        [s_lv_prefsItem setKeyEquivalent:[NSString stringWithUTF8String:s_lv_prefsHostKey]];
        [s_lv_prefsItem setKeyEquivalentModifierMask:s_lv_prefsHostMods];
    }
    s_lv_prefsItem       = nil;
    s_lv_prefsHostTarget = nil;
    s_lv_prefsHostAction = NULL;
    s_lv_prefsHostKey[0] = '\0';
    s_lv_prefsHostMods   = 0;
    s_lv_prefsAdded      = NO;
}

void lv_mac_menubar_install(struct SDL_Window *win, struct LogViewerState *lvState) {
    (void)win;
    s_lv_state = lvState;

    if (s_lv_bridge == nil) {
        s_lv_bridge = [[LVMenuBridge alloc] init];
    }

    NSMenu *previousMain = [NSApp mainMenu];
    s_lv_savedMainMenu = previousMain;

    /* Embedded path is "host process running, host main menu installed".
     * Standalone path is "no host menu yet" (fresh app launch). */
    BOOL embedded = (previousMain != nil && [previousMain numberOfItems] > 0);

    NSMenu *mainMenu = [[NSMenu alloc] initWithTitle:@""];

    if (embedded) {
        lv_reuseHostAppMenu(mainMenu, previousMain);
    } else {
        lv_buildStandaloneAppMenu(mainMenu);
    }
    /* Inside WinBolo only: the standalone viewer has no settings window. */
    if (lv_imgui_main_menu_has_settings()) {
        lv_attachSettingsItem([[mainMenu itemAtIndex:0] submenu]);
    }

    /* File menu */
    NSMenuItem *fileItem = [mainMenu addItemWithTitle:LANG_STR(STR_MENU_FILE) action:nil keyEquivalent:@""];
    NSMenu *fileMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_MENU_FILE)];
    [fileItem setSubmenu:fileMenu];
    [fileMenu setAutoenablesItems:NO];

    NSMenuItem *openWbnItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_MENU_OPEN_WBN)
        action:@selector(onOpenWbn:)
        keyEquivalent:@""];
    [openWbnItem setTarget:s_lv_bridge];
    [fileMenu addItem:openWbnItem];
    s_lv_openWbnItem = openWbnItem;

    NSMenuItem *openItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_MENU_OPEN)
        action:@selector(onOpenFile:)
        keyEquivalent:@"o"];
    [openItem setTarget:s_lv_bridge];
    [fileMenu addItem:openItem];
    s_lv_openItem = openItem;

    NSMenuItem *saveMapItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_SAVE_MAP)
        action:@selector(onSaveMap:)
        keyEquivalent:@"s"];
    [saveMapItem setTarget:s_lv_bridge];
    [fileMenu addItem:saveMapItem];
    s_lv_saveMapItem = saveMapItem;

    /* The two items the in-window File menu has below Save Map. Each
     * handler checks for itself whether it may run. */
    NSMenuItem *saveLogItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_MENU_SAVE_LOG)
        action:@selector(onSaveLog:)
        keyEquivalent:@""];
    [saveLogItem setTarget:s_lv_bridge];
    [fileMenu addItem:saveLogItem];
    s_lv_saveLogItem = saveLogItem;

    NSMenuItem *openSpItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_MENU_OPEN_SP)
        action:@selector(onOpenSinglePlayer:)
        keyEquivalent:@""];
    [openSpItem setTarget:s_lv_bridge];
    [openSpItem setToolTip:LANG_STR(STR_LV_MENU_OPEN_SP_TIP)];
    [fileMenu addItem:openSpItem];
    s_lv_openSpItem = openSpItem;

    /* Embedded gets a "Return to Main Menu" entry in the File menu;
     * standalone gets no File-menu quit (Quit lives in the app menu). */
    if (embedded) {
        NSMenuItem *fileSep = [NSMenuItem separatorItem];
        [fileMenu addItem:fileSep];
        s_lv_fileSepItem = fileSep;
        NSMenuItem *returnItem = [[NSMenuItem alloc]
            initWithTitle:LANG_STR(STR_MAPEDIT_MENU_RETURN)
            action:@selector(onReturn:)
            keyEquivalent:@""];
        [returnItem setTarget:s_lv_bridge];
        [fileMenu addItem:returnItem];
        s_lv_returnItem = returnItem;
    } else {
        s_lv_returnItem = nil;
        s_lv_fileSepItem = nil;
    }

    /* A live game watched from the game (spectatorRun) has one File item,
     * which asks to leave. It is hidden, and the other File items shown,
     * whenever the feed is not live (lv_mac_menubar_refresh). */
    NSMenuItem *leaveItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_MENU_LEAVE_SPECTATING)
        action:@selector(onLeaveSpectating:)
        keyEquivalent:@""];
    [leaveItem setTarget:s_lv_bridge];
    [leaveItem setHidden:YES];
    [fileMenu addItem:leaveItem];
    s_lv_leaveItem = leaveItem;

    /* Action menu */
    NSMenuItem *actionItem = [mainMenu addItemWithTitle:LANG_STR(STR_LV_MENU_ACTION) action:nil keyEquivalent:@""];
    NSMenu *actionMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_LV_MENU_ACTION)];
    [actionItem setSubmenu:actionMenu];
    [actionMenu setAutoenablesItems:NO];

    NSMenuItem *playItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_PLAY)
        action:@selector(onPlay:)
        keyEquivalent:@"p"];
    [playItem setTarget:s_lv_bridge];
    [actionMenu addItem:playItem];
    s_lv_playItem = playItem;

    NSMenuItem *pauseItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_PAUSE)
        action:@selector(onPause:)
        keyEquivalent:@"u"];
    [pauseItem setTarget:s_lv_bridge];
    [actionMenu addItem:pauseItem];
    s_lv_pauseItem = pauseItem;

    /* ⌘S is already bound to Save Map on Mac (the Mac convention).
     * Use ⌘. for Stop — the Mac convention for "stop the current
     * operation". The in-window ImGui menu keeps "Ctrl+S" for non-Mac. */
    NSMenuItem *stopItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_STOP)
        action:@selector(onStop:)
        keyEquivalent:@"."];
    [stopItem setTarget:s_lv_bridge];
    [actionMenu addItem:stopItem];
    s_lv_stopItem = stopItem;

    [actionMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *ffItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_FAST_FORWARD)
        action:@selector(onFastForward:)
        keyEquivalent:@"f"];
    [ffItem setTarget:s_lv_bridge];
    [actionMenu addItem:ffItem];
    s_lv_fastForwardItem = ffItem;

    NSMenuItem *rwItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_REWIND)
        action:@selector(onRewind:)
        keyEquivalent:@"r"];
    [rwItem setTarget:s_lv_bridge];
    [actionMenu addItem:rwItem];
    s_lv_rewindItem = rwItem;

    /* Recording mode: the GIF controls (imgui_clip_gif.h). */
    NSMenuItem *gifSep = [NSMenuItem separatorItem];
    [actionMenu addItem:gifSep];
    s_lv_gifSepItem = gifSep;

    NSMenuItem *gifItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_RECORD_MODE)
        action:@selector(onRecordMode:)
        keyEquivalent:@"g"];
    [gifItem setTarget:s_lv_bridge];
    [gifItem setToolTip:LANG_STR(STR_LV_RECORD_MODE_TIP)];
    [actionMenu addItem:gifItem];
    s_lv_recordModeItem = gifItem;

    /* Options menu */
    NSMenuItem *optionsItem = [mainMenu addItemWithTitle:LANG_STR(STR_MAPEDIT_MENU_OPTIONS) action:nil keyEquivalent:@""];
    NSMenu *optionsMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_MAPEDIT_MENU_OPTIONS)];
    [optionsItem setSubmenu:optionsMenu];
    [optionsMenu setAutoenablesItems:NO];

    /* Zoom submenu — per-step items are rebuilt on refresh when the step
     * count changes (it depends on the loaded log's preferences). */
    NSMenuItem *zoomRoot = [optionsMenu addItemWithTitle:LANG_STR(STR_LV_ZOOM) action:nil keyEquivalent:@""];
    NSMenu *zoomMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_LV_ZOOM)];
    [zoomRoot setSubmenu:zoomMenu];
    [zoomMenu setAutoenablesItems:NO];
    s_lv_zoomMenu = zoomMenu;

    NSMenuItem *zoomInItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_ZOOM_IN)
        action:@selector(onZoomIn:)
        keyEquivalent:@"+"];
    [zoomInItem setTarget:s_lv_bridge];
    s_lv_zoomInItem = zoomInItem;

    NSMenuItem *zoomOutItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_ZOOM_OUT)
        action:@selector(onZoomOut:)
        keyEquivalent:@"-"];
    [zoomOutItem setTarget:s_lv_bridge];
    s_lv_zoomOutItem = zoomOutItem;
    /* Items are added into the submenu by refresh after the step rebuild. */

    /* Mode submenu */
    NSMenuItem *modeRoot = [optionsMenu addItemWithTitle:LANG_STR(STR_LV_MODE) action:nil keyEquivalent:@""];
    NSMenu *modeMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_LV_MODE)];
    [modeRoot setSubmenu:modeMenu];
    [modeMenu setAutoenablesItems:NO];

    NSMenuItem *modeInfo = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_MODE_INFO)
        action:@selector(onModeInfo:)
        keyEquivalent:@"i"];
    [modeInfo setTarget:s_lv_bridge];
    [modeMenu addItem:modeInfo];
    s_lv_modeInfoItem = modeInfo;

    NSMenuItem *modeSelect = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_SELECT_TEAM)
        action:@selector(onModeSelectTeam:)
        keyEquivalent:@"c"];
    [modeSelect setTarget:s_lv_bridge];
    [modeMenu addItem:modeSelect];
    s_lv_modeSelectItem = modeSelect;

    NSMenuItem *tankCentred = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_TANK_CENTRED)
        action:@selector(onToggleTankCentred:)
        keyEquivalent:@"t"];
    [tankCentred setTarget:s_lv_bridge];
    [optionsMenu addItem:tankCentred];
    s_lv_tankCentredItem = tankCentred;

    [optionsMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *useTeamColours = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_USE_TEAM_COLOURS)
        action:@selector(onToggleUseTeamColours:)
        keyEquivalent:@""];
    [useTeamColours setTarget:s_lv_bridge];
    [optionsMenu addItem:useTeamColours];
    s_lv_useTeamColoursItem = useTeamColours;

    NSMenuItem *pillNumbers = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_PILL_NUMBERS)
        action:@selector(onTogglePillNumbers:)
        keyEquivalent:@""];
    [pillNumbers setTarget:s_lv_bridge];
    [pillNumbers setToolTip:LANG_STR(STR_LV_PILL_NUMBERS_TIP)];
    [optionsMenu addItem:pillNumbers];
    s_lv_pillNumbersItem = pillNumbers;

    NSMenuItem *baseNumbers = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_BASE_NUMBERS)
        action:@selector(onToggleBaseNumbers:)
        keyEquivalent:@""];
    [baseNumbers setTarget:s_lv_bridge];
    [baseNumbers setToolTip:LANG_STR(STR_LV_BASE_NUMBERS_TIP)];
    [optionsMenu addItem:baseNumbers];
    s_lv_baseNumbersItem = baseNumbers;

    NSMenuItem *regions = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MAPEDIT_SCENARIO_REGIONS)
        action:@selector(onToggleRegions:)
        keyEquivalent:@""];
    [regions setTarget:s_lv_bridge];
    [regions setToolTip:LANG_STR(STR_LV_REGIONS_TIP)];
    [optionsMenu addItem:regions];
    s_lv_regionsItem = regions;

    NSMenuItem *hitBoxes = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_HIT_BOXES)
        action:@selector(onToggleHitBoxes:)
        keyEquivalent:@""];
    [hitBoxes setTarget:s_lv_bridge];
    [hitBoxes setToolTip:LANG_STR(STR_LV_HIT_BOXES_TIP)];
    [optionsMenu addItem:hitBoxes];
    s_lv_hitBoxesItem = hitBoxes;

    [optionsMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *tankBars = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_TANK_BARS)
        action:@selector(onToggleTankBars:)
        keyEquivalent:@""];
    [tankBars setTarget:s_lv_bridge];
    [tankBars setToolTip:LANG_STR(STR_LV_TANK_BARS_TIP)];
    [optionsMenu addItem:tankBars];
    s_lv_tankBarsItem = tankBars;

    NSMenuItem *builderStatus = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_BUILDER_STATUS)
        action:@selector(onToggleBuilderStatus:)
        keyEquivalent:@""];
    [builderStatus setTarget:s_lv_bridge];
    [builderStatus setToolTip:LANG_STR(STR_LV_BUILDER_STATUS_TIP)];
    [optionsMenu addItem:builderStatus];
    s_lv_builderStatusItem = builderStatus;

    [optionsMenu addItem:[NSMenuItem separatorItem]];

    /* Exception to the both-bars rule (docs/architecture/frontends.md,
     * "Contract — both bars in lockstep"): the in-window View menu's player lag view
     * item (STR_LV_LAG_MENU, imgui_main_menu.cpp) has no native twin. The
     * item is there only while the "Player Lag View" setting is on, and is
     * enabled only for the selected tank at the playhead. The Tank panel's
     * check box turns the same view on and off, and it works with the
     * native bar. Its key, Cmd+L (and Control+L), is read by the in-window
     * bar's key handler (handle_keyboard_shortcuts), which runs here too;
     * no item of this bar may take Cmd+L. */

    /* No Screen-True items: while that view is on, the chosen player's own
     * shells are drawn at the present and explode at once where they end
     * (lv_shell_owner.h, lv_early_blast.h), as in the in-window menu. */

    /* Animate Rewind and Fast Forward, in the in-window menu's place. */
    NSMenuItem *jumpAnim = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_JUMP_ANIM)
        action:@selector(onToggleJumpAnim:)
        keyEquivalent:@""];
    [jumpAnim setTarget:s_lv_bridge];
    [optionsMenu addItem:jumpAnim];
    s_lv_jumpAnimItem = jumpAnim;

    /* Animate Seek, in the in-window menu's place. */
    NSMenuItem *seekAnim = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_SEEK_ANIM)
        action:@selector(onToggleSeekAnim:)
        keyEquivalent:@""];
    [seekAnim setTarget:s_lv_bridge];
    [optionsMenu addItem:seekAnim];
    s_lv_seekAnimItem = seekAnim;

    NSMenuItem *soundEffects = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_SOUND_EFFECTS)
        action:@selector(onToggleSoundEffects:)
        keyEquivalent:@""];
    [soundEffects setTarget:s_lv_bridge];
    [optionsMenu addItem:soundEffects];
    s_lv_soundEffectsItem = soundEffects;

    /* Volume submenu — mirrors the main game's preset list. */
    NSMenuItem *volumeRoot = [optionsMenu addItemWithTitle:LANG_STR(STR_MENU_VOLUME)
                                                    action:nil
                                             keyEquivalent:@""];
    NSMenu *volumeMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_MENU_VOLUME)];
    [volumeRoot setSubmenu:volumeMenu];

    const int lvVolumePresets[] = { 0, 25, 50, 75, 100 };
    for (size_t i = 0; i < sizeof(lvVolumePresets) / sizeof(lvVolumePresets[0]); i++) {
        int pct = lvVolumePresets[i];
        NSString *title = (pct == 0)
            ? LANG_STR(STR_VOLUME_MUTE)
            : [NSString stringWithFormat:@"%d%%", pct];
        NSMenuItem *item = [[NSMenuItem alloc]
            initWithTitle:title
            action:@selector(onSetSoundVolume:)
            keyEquivalent:@""];
        [item setTarget:s_lv_bridge];
        [item setTag:pct];
        [volumeMenu addItem:item];
    }
    s_lv_volumeMenu = volumeMenu;

    [optionsMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *hideLobby = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_HIDE_LOBBY)
        action:@selector(onToggleHideLobby:)
        keyEquivalent:@""];
    [hideLobby setTarget:s_lv_bridge];
    [optionsMenu addItem:hideLobby];
    s_lv_hideLobbyItem = hideLobby;

    NSMenuItem *dnsLookups = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_DNS_LOOKUPS)
        action:@selector(onToggleDnsLookups:)
        keyEquivalent:@""];
    [dnsLookups setTarget:s_lv_bridge];
    [optionsMenu addItem:dnsLookups];
    s_lv_dnsLookupsItem = dnsLookups;

    [optionsMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *teamColoursDialog = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_TEAM_COLOURS)
        action:@selector(onTeamColoursDialog:)
        keyEquivalent:@""];
    [teamColoursDialog setTarget:s_lv_bridge];
    [optionsMenu addItem:teamColoursDialog];

    /* Windows menu — Log Viewer's panel toggles. Not [NSApp setWindowsMenu:]
     * since this isn't the standard Mac Window menu. */
    NSMenuItem *winRoot = [mainMenu addItemWithTitle:LANG_STR(STR_LV_MENU_WINDOWS) action:nil keyEquivalent:@""];
    NSMenu *winMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_LV_MENU_WINDOWS)];
    [winRoot setSubmenu:winMenu];
    [winMenu setAutoenablesItems:NO];

    NSMenuItem *winControls = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_CONTROLS)
        action:@selector(onToggleControls:)
        keyEquivalent:@"1"];
    [winControls setTarget:s_lv_bridge];
    [winMenu addItem:winControls];
    s_lv_winControlsItem = winControls;

    NSMenuItem *winEvents = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_EVENTS)
        action:@selector(onToggleEvents:)
        keyEquivalent:@"2"];
    [winEvents setTarget:s_lv_bridge];
    [winMenu addItem:winEvents];
    s_lv_winEventsItem = winEvents;

    NSMenuItem *winGameInfo = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_GAMEINFO)
        action:@selector(onToggleGameInfo:)
        keyEquivalent:@"3"];
    [winGameInfo setTarget:s_lv_bridge];
    [winMenu addItem:winGameInfo];
    s_lv_winGameInfoItem = winGameInfo;

    NSMenuItem *winItemInfo = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_ITEMINFO)
        action:@selector(onToggleItemInfo:)
        keyEquivalent:@"4"];
    [winItemInfo setTarget:s_lv_bridge];
    [winMenu addItem:winItemInfo];
    s_lv_winItemInfoItem = winItemInfo;

    NSMenuItem *winComments = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_COMMENTS)
        action:@selector(onToggleComments:)
        keyEquivalent:@"5"];
    [winComments setTarget:s_lv_bridge];
    [winMenu addItem:winComments];
    s_lv_winCommentsItem = winComments;

    NSMenuItem *winHud = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_HUD)
        action:@selector(onToggleHud:)
        keyEquivalent:@"6"];
    [winHud setTarget:s_lv_bridge];
    [winMenu addItem:winHud];
    s_lv_winHudItem = winHud;

    NSMenuItem *winOverview = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_OVERVIEW)
        action:@selector(onToggleOverview:)
        keyEquivalent:@"7"];
    [winOverview setTarget:s_lv_bridge];
    [winMenu addItem:winOverview];
    s_lv_winOverviewItem = winOverview;

    NSMenuItem *winTank = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_TANK)
        action:@selector(onToggleTank:)
        keyEquivalent:@"8"];
    [winTank setTarget:s_lv_bridge];
    [winMenu addItem:winTank];
    s_lv_winTankItem = winTank;

    /* What the Tank panel shows under its gauges, as in the in-window menu. */
    NSMenuItem *tankBase = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_TANK_SHOW_BASE)
        action:@selector(onToggleTankBase:)
        keyEquivalent:@""];
    [tankBase setTarget:s_lv_bridge];
    [winMenu addItem:tankBase];
    s_lv_tankBaseItem = tankBase;

    NSMenuItem *tankLag = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_TANK_SHOW_LAG)
        action:@selector(onToggleTankLag:)
        keyEquivalent:@""];
    [tankLag setTarget:s_lv_bridge];
    [winMenu addItem:tankLag];
    s_lv_tankLagItem = tankLag;

    NSMenuItem *winChat = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_CHAT)
        action:@selector(onToggleChat:)
        keyEquivalent:@"9"];
    [winChat setTarget:s_lv_bridge];
    [winMenu addItem:winChat];
    s_lv_winChatItem = winChat;

    NSMenuItem *winClips = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_CLIPS)
        action:@selector(onToggleClips:)
        keyEquivalent:@"0"];
    [winClips setTarget:s_lv_bridge];
    [winMenu addItem:winClips];
    s_lv_winClipsItem = winClips;

    NSMenuItem *winScnPanel = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_SCNPANEL_SETTINGS_TITLE)
        action:@selector(onToggleScenarioPanel:)
        keyEquivalent:@""];
    [winScnPanel setTarget:s_lv_bridge];
    [winMenu addItem:winScnPanel];
    s_lv_winScnPanelItem = winScnPanel;

    NSMenuItem *winCoach = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_COACH_BTN)
        action:@selector(onToggleCoach:)
        keyEquivalent:@""];
    [winCoach setTarget:s_lv_bridge];
    [winMenu addItem:winCoach];
    s_lv_winCoachItem = winCoach;

    NSMenuItem *winBotHosts = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_WIN_BOT_HOSTS)
        action:@selector(onToggleBotHosts:)
        keyEquivalent:@""];
    [winBotHosts setTarget:s_lv_bridge];
    [winMenu addItem:winBotHosts];
    s_lv_winBotHostsItem = winBotHosts;

    [winMenu addItem:[NSMenuItem separatorItem]];

    /* The right-side dock, as in the in-window menu: the option, the reset
     * that floats every panel, and the reset that stacks them in the dock. */
    NSMenuItem *dockEnabled = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_DOCK_ENABLED)
        action:@selector(onToggleDockEnabled:)
        keyEquivalent:@""];
    [dockEnabled setTarget:s_lv_bridge];
    [winMenu addItem:dockEnabled];
    s_lv_dockEnabledItem = dockEnabled;

    /* The other three sidebars, in the in-window menu's order. */
    NSMenuItem *dockLeft = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_DOCK_LEFT)
        action:@selector(onToggleDockLeft:)
        keyEquivalent:@""];
    [dockLeft setTarget:s_lv_bridge];
    [winMenu addItem:dockLeft];
    s_lv_dockLeftItem = dockLeft;

    NSMenuItem *dockTop = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_DOCK_TOP)
        action:@selector(onToggleDockTop:)
        keyEquivalent:@""];
    [dockTop setTarget:s_lv_bridge];
    [winMenu addItem:dockTop];
    s_lv_dockTopItem = dockTop;

    NSMenuItem *dockBottom = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_DOCK_BOTTOM)
        action:@selector(onToggleDockBottom:)
        keyEquivalent:@""];
    [dockBottom setTarget:s_lv_bridge];
    [winMenu addItem:dockBottom];
    s_lv_dockBottomItem = dockBottom;

    /* The option of each sidebar, as the in-window menu has it: the part of
     * the sidebar past its panels is clear and shows the map. */
    {
        static const struct { int side; int label; } kClearSides[] = {
            { LV_DOCK_RIGHT,  STR_LV_DOCK_ENABLED },
            { LV_DOCK_LEFT,   STR_LV_DOCK_LEFT },
            { LV_DOCK_TOP,    STR_LV_DOCK_TOP },
            { LV_DOCK_BOTTOM, STR_LV_DOCK_BOTTOM },
        };
        NSMenuItem *clearRoot = [winMenu addItemWithTitle:LANG_STR(STR_LV_DOCK_TRANSPARENT)
                                                   action:nil
                                            keyEquivalent:@""];
        NSMenu *clearMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_LV_DOCK_TRANSPARENT)];
        [clearRoot setSubmenu:clearMenu];
        for (size_t i = 0; i < sizeof(kClearSides) / sizeof(kClearSides[0]); i++) {
            NSMenuItem *item = [[NSMenuItem alloc]
                initWithTitle:LANG_STR(kClearSides[i].label)
                action:@selector(onToggleDockClear:)
                keyEquivalent:@""];
            [item setTag:kClearSides[i].side];
            [item setTarget:s_lv_bridge];
            [clearMenu addItem:item];
        }
        s_lv_dockClearMenu = clearMenu;
    }

    [winMenu addItem:[NSMenuItem separatorItem]];

    NSMenuItem *resetWindows = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_RESET_WINDOWS)
        action:@selector(onResetWindows:)
        keyEquivalent:@""];
    [resetWindows setTarget:s_lv_bridge];
    [winMenu addItem:resetWindows];

    NSMenuItem *resetIntoDock = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_LV_RESET_WINDOWS_DOCK)
        action:@selector(onResetWindowsIntoDock:)
        keyEquivalent:@""];
    [resetIntoDock setTarget:s_lv_bridge];
    [winMenu addItem:resetIntoDock];
    s_lv_resetIntoDockItem = resetIntoDock;

    [winMenu addItem:[NSMenuItem separatorItem]];

    /* Full screen, as the game's Window menu has it: the viewer's own
     * command (the one Alt+Enter gives) and not AppKit's toggleFullScreen:,
     * with the game's title and the game's shortcut, Control-Command-F. The
     * state shows as a checkmark. */
    NSMenuItem *fullScreenItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_ENTER_FULL_SCREEN)
        action:@selector(onToggleFullScreen:)
        keyEquivalent:@"f"];
    [fullScreenItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagControl];
    [fullScreenItem setTarget:s_lv_bridge];
    [winMenu addItem:fullScreenItem];
    s_lv_fullScreenItem = fullScreenItem;

    /* Help menu — kept symmetric with the in-window ImGui menu so the
     * Win/Linux/Web rendering of this menu doesn't diverge. About is
     * also present in the standalone app menu via STR_MENU_ABOUT_LV. */
    NSMenuItem *helpRoot = [mainMenu addItemWithTitle:LANG_STR(STR_MENU_HELP) action:nil keyEquivalent:@""];
    NSMenu *helpMenu = [[NSMenu alloc] initWithTitle:LANG_STR(STR_MENU_HELP)];
    [helpRoot setSubmenu:helpMenu];
    [helpMenu setAutoenablesItems:NO];

    NSMenuItem *helpItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_HELP)
        action:@selector(onHelp:)
        keyEquivalent:@""];
    [helpItem setTarget:s_lv_bridge];
    [helpMenu addItem:helpItem];

    NSMenuItem *aboutItem = [[NSMenuItem alloc]
        initWithTitle:LANG_STR(STR_MENU_ABOUT)
        action:@selector(onAbout:)
        keyEquivalent:@""];
    [aboutItem setTarget:s_lv_bridge];
    [helpMenu addItem:aboutItem];

    /* Force the zoom submenu to be rebuilt on first refresh. */
    s_lv_zoomStepsBuilt = -1;

    [NSApp setMainMenu:mainMenu];
}

void lv_mac_menubar_set_enabled(bool enabled) {
    NSMenu *mainMenu = [NSApp mainMenu];
    /* Item 0 is the application menu. */
    for (NSInteger i = 1; i < [mainMenu numberOfItems]; i++) {
        [[mainMenu itemAtIndex:i] setEnabled:(enabled ? YES : NO)];
    }
}

void lv_mac_menubar_uninstall(void) {
    /* Before the app menu goes back to the host, while the item is still
     * where it was found or put. */
    lv_detachSettingsItem();

    /* Return the host's app submenu to its original NSMenuItem before we
     * tear down our mainMenu — AppKit needs the binding back to a single
     * owner. The detach-from-our-side happens implicitly when NSApp's
     * mainMenu changes (and our NSMenu is released), but doing it
     * explicitly avoids relying on that ordering. */
    if (s_lv_hostAppItem && s_lv_hostAppSubmenu) {
        NSMenu *lvMain = [NSApp mainMenu];
        if (lvMain && [lvMain numberOfItems] > 0) {
            [[lvMain itemAtIndex:0] setSubmenu:nil];
        }
        [s_lv_hostAppItem setSubmenu:s_lv_hostAppSubmenu];
        s_lv_hostAppItem    = nil;
        s_lv_hostAppSubmenu = nil;
    }

    if (s_lv_savedMainMenu) {
        [NSApp setMainMenu:s_lv_savedMainMenu];
    } else {
        /* Standalone exits the process right after this; an empty menu
         * stub keeps NSApp happy in case anything queries it. */
        [NSApp setMainMenu:[[NSMenu alloc] initWithTitle:@""]];
    }
    s_lv_savedMainMenu = nil;
    s_lv_state = NULL;
    s_lv_openWbnItem = nil;
    s_lv_openItem = nil;
    s_lv_fileSepItem = nil;
    s_lv_leaveItem = nil;
    s_lv_saveMapItem = nil;
    s_lv_saveLogItem = nil;
    s_lv_openSpItem  = nil;
    s_lv_returnItem = nil;
    s_lv_playItem = nil;
    s_lv_pauseItem = nil;
    s_lv_stopItem = nil;
    s_lv_fastForwardItem = nil;
    s_lv_rewindItem = nil;
    s_lv_gifSepItem = nil;
    s_lv_recordModeItem = nil;
    s_lv_zoomMenu = nil;
    s_lv_zoomInItem = nil;
    s_lv_zoomOutItem = nil;
    s_lv_modeInfoItem = nil;
    s_lv_modeSelectItem = nil;
    s_lv_useTeamColoursItem = nil;
    s_lv_tankCentredItem = nil;
    s_lv_hideLobbyItem = nil;
    s_lv_regionsItem = nil;
    s_lv_tankBarsItem = nil;
    s_lv_builderStatusItem = nil;
    s_lv_pillNumbersItem = nil;
    s_lv_baseNumbersItem = nil;
    s_lv_hitBoxesItem = nil;
    s_lv_jumpAnimItem = nil;
    s_lv_seekAnimItem = nil;
    s_lv_soundEffectsItem = nil;
    s_lv_volumeMenu = nil;
    s_lv_dnsLookupsItem = nil;
    s_lv_winControlsItem = nil;
    s_lv_winEventsItem = nil;
    s_lv_winGameInfoItem = nil;
    s_lv_winItemInfoItem = nil;
    s_lv_winCommentsItem = nil;
    s_lv_winHudItem = nil;
    s_lv_winOverviewItem = nil;
    s_lv_winTankItem = nil;
    s_lv_tankBaseItem = nil;
    s_lv_tankLagItem = nil;
    s_lv_winChatItem = nil;
    s_lv_winBotHostsItem = nil;
    s_lv_winCoachItem = nil;
    s_lv_winClipsItem = nil;
    s_lv_winScnPanelItem = nil;
    s_lv_dockEnabledItem = nil;
    s_lv_dockLeftItem = nil;
    s_lv_dockTopItem = nil;
    s_lv_dockBottomItem = nil;
    s_lv_dockClearMenu = nil;
    s_lv_resetIntoDockItem = nil;
    s_lv_fullScreenItem = nil;
    s_lv_zoomStepsBuilt = -1;
}

void lv_mac_menubar_refresh(const struct LvMenuState *s) {
    if (!s) return;

    /* A live game watched from the game (s->live): the same menus as the
     * in-window menu bar has there. The File menu has only Leave spectating,
     * and Stop, Hide Lobby and the Comments panel are not there. A hidden
     * item is also turned off, so its key does nothing. */
    const BOOL live = s->live ? YES : NO;
    if (s_lv_openWbnItem) {
        [s_lv_openWbnItem setHidden:live];
        [s_lv_openWbnItem setEnabled:!live];
    }
    if (s_lv_openItem) {
        [s_lv_openItem setHidden:live];
        [s_lv_openItem setEnabled:!live];
    }
    if (s_lv_saveMapItem) {
        [s_lv_saveMapItem setHidden:live];
        [s_lv_saveMapItem setEnabled:((s->isLoaded && !live) ? YES : NO)];
    }
    if (s_lv_saveLogItem) {
        [s_lv_saveLogItem setHidden:live];
        [s_lv_saveLogItem setEnabled:(lv_windowCanSaveLog() ? YES : NO)];
    }
    if (s_lv_openSpItem) {
        [s_lv_openSpItem setHidden:live];
        [s_lv_openSpItem setEnabled:(lv_windowCanOpenSinglePlayer() ? YES : NO)];
    }
    if (s_lv_fileSepItem) [s_lv_fileSepItem setHidden:live];
    if (s_lv_returnItem) {
        [s_lv_returnItem setHidden:live];
        [s_lv_returnItem setEnabled:!live];
    }
    if (s_lv_leaveItem) {
        [s_lv_leaveItem setHidden:!live];
        [s_lv_leaveItem setEnabled:live];
    }

    if (s_lv_playItem)        [s_lv_playItem        setEnabled:((s->isLoaded && !s->playIsPlaying) ? YES : NO)];
    if (s_lv_pauseItem)       [s_lv_pauseItem       setEnabled:((s->isLoaded &&  s->playIsPlaying) ? YES : NO)];
    if (s_lv_stopItem) {
        [s_lv_stopItem setHidden:live];
        [s_lv_stopItem setEnabled:((s->isLoaded && !live) ? YES : NO)];
    }
    if (s_lv_fastForwardItem) [s_lv_fastForwardItem setEnabled:(s->isLoaded ? YES : NO)];
    if (s_lv_rewindItem)      [s_lv_rewindItem      setEnabled:(s->isLoaded ? YES : NO)];
    /* A live game has no recording mode; nor has a build without the Clips
     * window. */
    {
        const BOOL noGif = (live || !s->gifAvailable) ? YES : NO;
        if (s_lv_gifSepItem) [s_lv_gifSepItem setHidden:noGif];
        if (s_lv_recordModeItem) {
            [s_lv_recordModeItem setHidden:noGif];
            [s_lv_recordModeItem setEnabled:(s->canToggleRecordMode ? YES : NO)];
            [s_lv_recordModeItem setState:(s->recordMode ? NSControlStateValueOn
                                                         : NSControlStateValueOff)];
        }
    }

    /* Mode submenu checkmarks. */
    if (s_lv_modeInfoItem)   [s_lv_modeInfoItem   setState:(s->modeInformation ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_modeSelectItem) [s_lv_modeSelectItem setState:(s->modeInformation ? NSControlStateValueOff : NSControlStateValueOn)];

    /* Use Team Colours is disabled while in gameView. */
    if (s_lv_useTeamColoursItem) {
        [s_lv_useTeamColoursItem setState:(s->useTeamColours ? NSControlStateValueOn : NSControlStateValueOff)];
        [s_lv_useTeamColoursItem setEnabled:(s->gameViewActive ? NO : YES)];
    }
    if (s_lv_tankCentredItem)  [s_lv_tankCentredItem  setState:(s->tankCentred  ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_hideLobbyItem) {
        [s_lv_hideLobbyItem setState:(s->hideLobby ? NSControlStateValueOn : NSControlStateValueOff)];
        [s_lv_hideLobbyItem setHidden:live];
        [s_lv_hideLobbyItem setEnabled:!live];
    }
    if (s_lv_regionsItem) {
        [s_lv_regionsItem setState:(s->showRegions ? NSControlStateValueOn : NSControlStateValueOff)];
        [s_lv_regionsItem setEnabled:(s->hasRegions ? YES : NO)];
    }
    if (s_lv_tankBarsItem) [s_lv_tankBarsItem setState:(s->tankBars ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_builderStatusItem) [s_lv_builderStatusItem setState:(s->builderStatus ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_pillNumbersItem) [s_lv_pillNumbersItem setState:(s->pillNumbers ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_baseNumbersItem) [s_lv_baseNumbersItem setState:(s->baseNumbers ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_hitBoxesItem) [s_lv_hitBoxesItem setState:(s->hitBoxes ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_jumpAnimItem) [s_lv_jumpAnimItem setState:(lv_imgui_get_jump_anim() ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_seekAnimItem) [s_lv_seekAnimItem setState:(lv_imgui_get_seek_anim() ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_soundEffectsItem) [s_lv_soundEffectsItem setState:(s->soundEffects ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_volumeMenu) {
        for (NSMenuItem *item in [s_lv_volumeMenu itemArray]) {
            [item setState:(([item tag] == s->soundVolume) ? NSControlStateValueOn : NSControlStateValueOff)];
        }
    }
    if (s_lv_dnsLookupsItem)   [s_lv_dnsLookupsItem   setState:(s->dnsLookups   ? NSControlStateValueOn : NSControlStateValueOff)];

    if (s_lv_winControlsItem) [s_lv_winControlsItem setState:(s->showControls ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winEventsItem)   [s_lv_winEventsItem   setState:(s->showEvents   ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winGameInfoItem) [s_lv_winGameInfoItem setState:(s->showGameInfo ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winItemInfoItem) [s_lv_winItemInfoItem setState:(s->showItemInfo ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winCommentsItem) {
        [s_lv_winCommentsItem setState:(s->showComments ? NSControlStateValueOn : NSControlStateValueOff)];
        [s_lv_winCommentsItem setHidden:live];
        [s_lv_winCommentsItem setEnabled:!live];
    }
    if (s_lv_winHudItem) [s_lv_winHudItem setState:(s->showHud ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winOverviewItem) [s_lv_winOverviewItem setState:(s->showOverview ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winTankItem) [s_lv_winTankItem setState:(s->showTank ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_tankBaseItem) [s_lv_tankBaseItem setState:(lv_g_tank_show_base ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_tankLagItem) [s_lv_tankLagItem setState:(lv_g_tank_show_lag ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winChatItem) [s_lv_winChatItem setState:(s->showChat ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winCoachItem) {
        [s_lv_winCoachItem setState:(s->showCoach ? NSControlStateValueOn : NSControlStateValueOff)];
        [s_lv_winCoachItem setHidden:live];
        [s_lv_winCoachItem setEnabled:!live];
    }
    if (s_lv_winBotHostsItem) [s_lv_winBotHostsItem setState:(s->showBotHosts ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_winClipsItem) {
        [s_lv_winClipsItem setHidden:(s->gifAvailable ? NO : YES)];
        [s_lv_winClipsItem setState:(s->showClips ? NSControlStateValueOn : NSControlStateValueOff)];
    }
    if (s_lv_winScnPanelItem) [s_lv_winScnPanelItem setState:(s->showScenarioPanel ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_dockEnabledItem) [s_lv_dockEnabledItem setState:(s->dockEnabled ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_dockLeftItem) [s_lv_dockLeftItem setState:(s->dockLeft ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_dockTopItem) [s_lv_dockTopItem setState:(s->dockTop ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_dockBottomItem) [s_lv_dockBottomItem setState:(s->dockBottom ? NSControlStateValueOn : NSControlStateValueOff)];
    if (s_lv_dockClearMenu) {
        for (NSMenuItem *item in [s_lv_dockClearMenu itemArray]) {
            const int side = (int)[item tag];
            [item setState:(lv_imgui_dock_get_side_clear(side) ? NSControlStateValueOn : NSControlStateValueOff)];
        }
    }
    if (s_lv_resetIntoDockItem) [s_lv_resetIntoDockItem setEnabled:(s->dockEnabled ? YES : NO)];
    if (s_lv_fullScreenItem) {
        [s_lv_fullScreenItem setState:(s->fullScreen ? NSControlStateValueOn : NSControlStateValueOff)];
        [s_lv_fullScreenItem setEnabled:(s->canFullScreen ? YES : NO)];
    }

    /* Zoom submenu — rebuild per-step items when the step count changes,
     * then mirror checkmarks every frame so wheel-zoom updates land. */
    if (s_lv_zoomMenu && s->zoomStepCount > 0) {
        if (s_lv_zoomStepsBuilt != s->zoomStepCount) {
            [s_lv_zoomMenu removeAllItems];
            for (int i = 0; i < s->zoomStepCount; i++) {
                float val = lv_drawGetZoomStepValue(i);
                NSString *label;
                if (val == (float)(int)val) {
                    label = [NSString stringWithFormat:@"%dx", (int)val];
                } else {
                    label = [NSString stringWithFormat:@"%.1fx", val];
                }
                NSMenuItem *it = [[NSMenuItem alloc]
                    initWithTitle:label
                    action:@selector(onZoomStep:)
                    keyEquivalent:@""];
                [it setTarget:s_lv_bridge];
                [it setTag:i];
                [s_lv_zoomMenu addItem:it];
            }
            [s_lv_zoomMenu addItem:[NSMenuItem separatorItem]];
            if (s_lv_zoomInItem)  [s_lv_zoomMenu addItem:s_lv_zoomInItem];
            if (s_lv_zoomOutItem) [s_lv_zoomMenu addItem:s_lv_zoomOutItem];
            s_lv_zoomStepsBuilt = s->zoomStepCount;
        }
        for (NSMenuItem *it in [s_lv_zoomMenu itemArray]) {
            if (it.action != @selector(onZoomStep:)) continue;
            [it setState:((it.tag == s->zoomStepIndex) ? NSControlStateValueOn : NSControlStateValueOff)];
        }
        if (s_lv_zoomInItem)  [s_lv_zoomInItem  setEnabled:((s->zoomStepIndex < s->zoomStepCount - 1) ? YES : NO)];
        if (s_lv_zoomOutItem) [s_lv_zoomOutItem setEnabled:((s->zoomStepIndex > 0) ? YES : NO)];
    }
}
