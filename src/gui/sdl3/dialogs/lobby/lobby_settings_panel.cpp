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
 * Name:          lobby_settings_panel.cpp
 * Purpose:       The Settings panel drawn over the lobby.
 *
 *                The tabs' contents are the shared ones in
 *                imgui_settings.cpp. This is the window round
 *                them for a lobby, which has to go on pumping
 *                its packets while Settings is up, so it is
 *                drawn inside the lobby's own frame rather
 *                than by the pre-game dialog's loop.
 *
 *                It is a plain window over a backdrop that
 *                takes the mouse, not an ImGui popup: Key
 *                Setup is a popup opened at the top level, and
 *                opening one there would close a popup this
 *                panel was drawn in.
 *
 *                (lobby_settings.cpp is something else: the
 *                form for the game's own rules.)
 *********************************************************/

#include <cstring>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"  /* ImGuiWindow — focus and drawing order */
#include "lobby_internal.h"
#include "dialog_footer.h"
#include "../../imgui_steam_nav.h"
#include "imgui_settings_rows.h"      /* the tabs draw their settings as rows */
#include "imgui_settings_workshop.h"  /* desktop only, as is the call below */
extern "C" {
#include "client_sim.h"
#include "client_net.h"   /* clientSimGetConnectState */
#include "imgui_lobby.h"     /* LobbyPendingWork */
#include "imgui_settings.h"
#include "imgui_display_mode.h"  /* the Keep this display mode? box */
#include "imgui_keyboard.h"
#include "imgui_keysetup.h"
#include "imgui_winbolonet.h"
#include "../../map_preview_popup.h"  /* mapPreviewPopupIsOpen */
#include "../../settings_locks.h"
#if defined(WINBOLO_SCENE3D)
#include "../../skin_turntable_3d.h"  /* letting the Skin tab's turntable go */
#endif
#include "../../../ui_mode.h"
#include "../../../lang.h"
#include "../../../gamefront.h"
#include "../../../input.h"
#include "../../../winbolo.h"  /* windowGetKeys */
#include "../../../../steam/steam_wrapper.h"
#if defined(WINBOLO_VOICE)
#include "../../../voice.h"
#endif
}

enum LobbySettingsTab {
    LST_GENERAL,
    LST_DISPLAY,
    LST_SKIN,
    LST_3D,
    LST_SOUND,
    LST_CONTROLS,
    LST_GAMEHUD,
    LST_HOSTING,
    LST_WORKSHOP,
    LST_NETWORK,
    LST_BLOCKED,
    LST_COUNT
};

static struct {
    bool           open;
    bool           takeFocus;   /* the next draw brings the panel to the front */
    int            activeTab;
    int            forceTab;    /* -1, or the tab the shoulder buttons picked */
    bool           inFront;     /* something was over the panel last frame */
    LangFileEntry *langs;       /* the language picker's rows, while open */
    int            langCount;
    LobbyPendingWork pending;   /* for the host, once the frame is presented */
} s_panel = { false, false, LST_GENERAL, -1, false, nullptr, 0,
              { false, false, -1 } };

bool lobbySettingsPanelIsOpen(void) {
    return s_panel.open;
}

bool lobbySettingsPanelMayOpen(void) {
    return settingsLobbyMayOpen(
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) || mapPreviewPopupIsOpen(),
        lobbyChooser()->open || lobbyScenarioChooserIsOpen());
}

void lobbySettingsPanelOpen(void) {
    if (s_panel.open || !lobbySettingsPanelMayOpen()) return;
    s_panel.open      = true;
    s_panel.takeFocus = true;
    s_panel.inFront   = false;
    s_panel.langs     = langPickerScan(&s_panel.langCount);
    imguiSettingsSeedPlayerName();
    /* The sign-in state is left as it is: the account is fixed while the
       lobby is up, so there is nothing to check it again for. */
    imguiWinbolonetReset();
}

/* Close and save, as the other Settings windows do: whatever changed goes
   into the preferences and up with the next sync. Safe outside a frame, where
   the lobby's loop calls it for the controller's cancel button. The
   Sound tab's hold on the microphone is left to lapse: the lobby goes on
   ticking voice, and its own voice row may be holding the microphone too. */
void lobbySettingsPanelClose(void) {
    if (!s_panel.open) return;
    s_panel.open     = false;
    s_panel.forceTab = -1;
    if (s_panel.langs != nullptr) {
        langPickerFreeEntries(s_panel.langs, s_panel.langCount);
        s_panel.langs     = nullptr;
        s_panel.langCount = 0;
    }
    keyItems liveKeys;
    windowGetKeys(&liveKeys);
    gameFrontPutPrefs(&liveKeys);
}

void lobbySettingsPanelReset(void) {
#if defined(WINBOLO_SCENE3D)
    /* Also with the panel shut a moment ago, before the turntable was let
       go of: behind the lobby may be the menu, where nothing would do it. */
    skinTurntable3dRelease();
#endif
    if (!s_panel.open) return;
    lobbySettingsPanelClose();
#if defined(WINBOLO_VOICE)
    /* The lobby is over. Behind it may be the menu, where nothing ticks voice
       and the microphone would stay open. */
    voiceSettingsSectionClosed();
#endif
}

extern "C" void imguiLobbyTakePendingWork(LobbyPendingWork *out) {
    *out = s_panel.pending;
    s_panel.pending.atlasRebuild = false;
    s_panel.pending.skinReload   = false;
    s_panel.pending.fullScreen   = -1;
}

/* Has the connection gone? The host is about to say so and leave. */
static bool lobbyConnectionOver(ClientSim *cs) {
    if (!clientSimHasTransport(cs)) return false;
    const ClientConnectState st = clientSimGetConnectState(cs);
    return st == CLIENT_CONNECT_SERVER_SHUTDOWN ||
           st == CLIENT_CONNECT_ERROR || st == CLIENT_CONNECT_KICKED;
}

static bool lobbySettingsTabPresent(int tab) {
    switch (tab) {
    case LST_3D:        /* the touch layout has no 3D view to set */
#if IMGUI_SETTINGS_3D_TAB
        return !uiModeIsTablet();
#else
        return false;
#endif
    case LST_CONTROLS:
#if defined(__ANDROID__)
        return false;
#else
        return !uiModeIsTablet();
#endif
    case LST_HOSTING:   /* a browser page can't listen for connections */
    case LST_NETWORK:
#if defined(__EMSCRIPTEN__)
        return false;
#else
        return true;
#endif
    case LST_WORKSHOP:
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
        return steam_workshop_available();
#else
        return false;
#endif
    default:
        return true;
    }
}

static langid lobbySettingsTabLabel(int tab) {
    switch (tab) {
    case LST_DISPLAY:  return STR_DLGSETTINGS_DISPLAY;
    case LST_SKIN:     return STR_DLGSETTINGS_TAB_SKIN;
    case LST_3D:       return STR_DLGSETTINGS_TAB_3D;
    case LST_SOUND:    return STR_DLGSETTINGS_SOUND;
    case LST_CONTROLS: return STR_LV_WIN_CONTROLS;
    case LST_GAMEHUD:  return STR_DLGSETTINGS_TAB_GAMEHUD;
    case LST_HOSTING:  return STR_DLGSETTINGS_TAB_HOSTING;
    case LST_WORKSHOP: return STR_DLGSETTINGS_WORKSHOP_HEADING;
    case LST_NETWORK:  return STR_DLGSETTINGS_NETWORK;
    case LST_BLOCKED:  return STR_DLGSETTINGS_TAB_BLOCKED;
    default:           return STR_DLGLOBBY_CHAT_GENERAL;
    }
}

static void lobbySettingsTabDraw(int tab, SettingsRenderCtx *ctx) {
    /* Every tab but the two lists draws its settings as rows. */
    const bool rows = tab != LST_WORKSHOP && tab != LST_BLOCKED;
    if (rows) settingsRowsBegin("##rows");
    switch (tab) {
    case LST_GENERAL:
        imguiSettingsRenderGeneralTab(ctx);
        imguiSettingsRenderLanguagePicker(s_panel.langs, s_panel.langCount, ctx);
#if defined(__IPHONEOS__)
        imguiSettingsRenderCrashReporting();
#endif
        break;
    case LST_DISPLAY:  imguiSettingsRenderDisplayTab(ctx);  break;
    case LST_SKIN:     imguiSettingsRenderSkinTab(ctx);     break;
#if IMGUI_SETTINGS_3D_TAB
    case LST_3D:       imguiSettingsRender3dTab(ctx);       break;
#endif
    case LST_SOUND:    imguiSettingsRenderSoundTab(ctx);    break;
    case LST_CONTROLS: imguiSettingsRenderControlsTab(ctx); break;
    case LST_GAMEHUD:  imguiSettingsRenderGameHudTab(ctx);  break;
#if !defined(__EMSCRIPTEN__)
    case LST_HOSTING:  imguiSettingsRenderHostingTab(ctx);  break;
    case LST_NETWORK:  imguiSettingsRenderNetworkTab(ctx);  break;
#endif
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    case LST_WORKSHOP: imguiSettingsWorkshopSection();      break;
#endif
    case LST_BLOCKED:  imguiSettingsRenderBlockedTab(ctx);  break;
    default: break;
    }
    if (rows) settingsRowsEnd();
}

/* Takes what the tabs and the Keep box asked for that has to wait until the
   frame is presented. */
static void lobbySettingsTakePending(const SettingsRenderCtx *ctx) {
    if (ctx->wantAtlasRebuild) s_panel.pending.atlasRebuild = true;
    if (ctx->wantSkinReload)   s_panel.pending.skinReload = true;
    if (ctx->pendingFullScreen >= 0) {
        s_panel.pending.fullScreen = ctx->pendingFullScreen;
    }
}

static SettingsRenderCtx lobbySettingsCtx(ClientSim *cs) {
    SettingsRenderCtx ctx = {};
    ctx.cs                = cs;
    ctx.inLobby           = true;
    ctx.pendingZoom       = 255;
    ctx.pendingFullScreen = -1;
    return ctx;
}

/* Darkens the lobby and takes every click and tap meant for it. */
static ImGuiWindow *lobbySettingsBackdrop(int winW, int winH) {
    const ImVec2 size((float)winW, (float)winH);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 140));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##lobbySettingsBackdrop", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                 ImGuiWindowFlags_NoDocking |
                 ImGuiWindowFlags_NoBringToFrontOnFocus |
                 ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::InvisibleButton("##hit", size);
    ImGuiWindow *backdrop = ImGui::GetCurrentWindow();
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return backdrop;
}

/* Does something behind the panel have the keyboard? A click on the backdrop
   gives it the focus, and a lobby control can ask for it. With a popup up the
   focus is the popup's business. */
static bool lobbySettingsFocusIsBehind(void) {
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) return false;
    const ImGuiWindow *nav = GImGui->NavWindow;
    if (nav == nullptr) return true;
    const char *name = nav->RootWindow->Name;
    return strcmp(name, "##LobbyBg") == 0 ||
           strcmp(name, "##lobbySettingsBackdrop") == 0;
}

/* The panel's own window. */
static void lobbySettingsPanelWindow(ClientSim *cs, float s, int winW, int winH) {
    if (lobbyConnectionOver(cs)) {
        lobbySettingsPanelClose();
        return;
    }

    const bool behind = lobbySettingsFocusIsBehind();
    ImGuiWindow *backdrop = lobbySettingsBackdrop(winW, winH);

    /* The pre-game dialog's size. */
    float panelW = SDL_clamp((float)winW * 0.8f, 680.0f * s, 900.0f * s);
    float panelH = 580.0f * s;
    if (panelW > (float)winW * 0.95f) panelW = (float)winW * 0.95f;
    if (panelH > (float)winH * 0.95f) panelH = (float)winH * 0.95f;

    ImGui::SetNextWindowPos(ImVec2(((float)winW - panelW) * 0.5f,
                                   ((float)winH - panelH) * 0.5f));
    ImGui::SetNextWindowSize(ImVec2(panelW, panelH));
    ImGui::SetNextWindowBgAlpha(0.97f);
    if (s_panel.takeFocus || behind) {
        ImGui::SetNextWindowFocus();
        s_panel.takeFocus = false;
    }
    ImGui::Begin("##LobbySettingsPanel", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
    /* A window that does not come to the front is made behind all the others,
       the lobby included, so the backdrop is put between the two. */
    ImGui::BringWindowToDisplayBehind(backdrop, ImGui::GetCurrentWindow());

    bool wantClose = WBUI::DrawPanelCloseX();

    {
        ImGui::SetWindowFontScale(1.4f);
        const char *title = langGetText(STR_DLGSETTINGS_TITLE);
        ImGui::SetCursorPosX((panelW - ImGui::CalcTextSize(title).x) * 0.5f);
        ImGui::TextUnformatted(title);
        ImGui::SetWindowFontScale(1.0f);
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    /* The tabs scroll; the Close button under them stays put. */
    const float footerH = ImGui::GetFrameHeightWithSpacing() +
                          ImGui::GetStyle().ItemSpacing.y * 3.0f + 4.0f;
    ImGui::BeginChild("##settingsScroll", ImVec2(0.0f, -footerH),
                      ImGuiChildFlags_NavFlattened);

    SettingsRenderCtx ctx = lobbySettingsCtx(cs);

    /* The shoulder buttons step through the tabs, unless a popup such as Key
       Setup is in front of them. */
    if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        int shift = (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) ? 1 : 0)
                  - (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) ? 1 : 0);
        if (shift == 0) shift = imguiSteamNavConsumeMenuTabShift();
        if (shift != 0) {
            int i = s_panel.activeTab;
            do {
                i = (i + shift + LST_COUNT) % LST_COUNT;
            } while (!lobbySettingsTabPresent(i) && i != s_panel.activeTab);
            s_panel.forceTab = i;
        }
    }

    /* More tabs than a narrow window has room for: the bar scrolls, as the
       other Settings windows' does. */
    if (ImGui::BeginTabBar("##settingsTabs",
                           ImGuiTabBarFlags_FittingPolicyScroll)) {
        for (int tab = 0; tab < LST_COUNT; tab++) {
            if (!lobbySettingsTabPresent(tab)) continue;
            /* The number after ### is the tab's ID, so a language change
               keeps the tab that is open. */
            char label[96];
            SDL_snprintf(label, sizeof(label), "%s###lst%d",
                         langGetText(lobbySettingsTabLabel(tab)), tab);
            if (!ImGui::BeginTabItem(label, nullptr,
                                     s_panel.forceTab == tab
                                         ? ImGuiTabItemFlags_SetSelected : 0)) {
                continue;
            }
            s_panel.activeTab = tab;
            ImGui::BeginChild("##tabBody", ImVec2(0, 0),
                              ImGuiChildFlags_NavFlattened);
            lobbySettingsTabDraw(tab, &ctx);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    s_panel.forceTab = -1;
    ImGui::EndChild(); /* ##settingsScroll */

    lobbySettingsTakePending(&ctx);
    /* Both hosts draw the popup after the lobby's frame. */
    if (ctx.wantKeySetup) imguiKeySetupOpenInGame();

    const int footer = WBUI::DialogFooter(/*cancelLabel*/ nullptr,
                                          /*confirmLabel*/ langGetText(STR_CLOSE));
    if (footer == WBUI::FOOTER_CONFIRM) wantClose = true;
    /* Escape, and the browser's controller cancel button; the other builds'
       comes through lobbySettingsPanelClose. A press that closed a list or the
       on-screen keyboard goes no further: ImGui has closed a list before this
       frame's widgets are drawn, so last frame is asked. */
    const bool padCancel =
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    if ((footer == WBUI::FOOTER_CANCEL || padCancel) && !s_panel.inFront) {
        wantClose = true;
    }
    s_panel.inFront = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) ||
                      keyboardIsOpen();
    ImGui::End();

    if (wantClose) lobbySettingsPanelClose();
}

void lobbySettingsPanelRender(ClientSim *cs, float s, int winW, int winH) {
    if (s_panel.open) lobbySettingsPanelWindow(cs, s, winW, winH);
#if defined(WINBOLO_SCENE3D)
    /* The Skin tab's turntable, let go of once the panel or its tab has been
       shut for a moment. */
    skinTurntable3dReleaseIfUnseen();
#endif
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    /* The "Keep this display mode?" box after a resolution is applied on the
       Display tab. Drawn here, not in the panel, so it stays up and counts
       down with the panel closed. */
    SettingsRenderCtx keep = lobbySettingsCtx(cs);
    imguiDisplayModeKeepBox(&keep);
    lobbySettingsTakePending(&keep);
#endif
}
