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
 * Name:          imgui_display_mode.cpp
 * Purpose:       See imgui_display_mode.h.
 *
 *                The full screen flag is still the one the game always had
 *                (gameFrontFullScreen, saved as "Show Full Screen Map"), set
 *                the way the old Full Screen tick set it. What is new is the
 *                kind of full screen, which is set on the window
 *                (display_mode_window.h), so Alt+Enter, the menus and the
 *                full screen map all use it without knowing about it.
 *********************************************************/

#include "imgui_display_mode.h"

#include <SDL3/SDL.h>
#include "imgui.h"
#include "imgui_dialog_utils.h"
#include "../display_mode.h"
#include "../display_mode_window.h"
#include "../sdl3draw.h"
#include "../../ui_mode.h"
#include "../../lang.h"

extern "C" void windowFullScreenChoose(bool on);

/* The popup's id, the same whatever the language. */
#define KEEP_BOX_ID "###displayModeKeep"

static struct {
    /* The ImGui frame the group was last drawn on, once seen; a gap means
       the Settings window has just been opened (or rebuilt) and the choice
       starts again from the window. */
    bool seen;
    int lastFrame;
    /* The window's own choice when the group last looked, and the choice
       shown in the group, which differs from it until Apply. */
    DisplayChoice liveSeen;
    DisplayChoice staged;
    DisplayModeEntry stagedRes;
    bool stagedResSet;
    /* The modes of the display the window is on. */
    DisplayModeEntry list[DISPLAY_MODE_LIST_MAX];
    int count;
    int desktopIdx;
    int displayX, displayY;
    SDL_DisplayID listDisplay;
    DisplayResBlock block;
    /* A kind to set on the window after the frame. */
    bool pending;
    DisplayModePrefs pendingKind;
    bool pendingIsTrial;   /* a resolution: the Keep box follows */
    bool pendingIsRevert;  /* the kind going back: saved already */
    /* The resolution on trial, and what Revert puts back. */
    DisplayKeepBox box;
    DisplayModePrefs trialKind;
    DisplayModePrefs prevKind;
    bool prevOn;
} s_dm;

extern "C" bool imguiDisplayModeOffered(void) {
    return !uiModeIsTablet() && !uiModeIsSteamDeck();
}

static DisplayChoice liveChoice(SDL_Window *win) {
    return displayChoiceOf(displayModeWindowIsFullScreen(win),
                           displayModeWindowKind(win));
}

/* The resolution the window is using, when it is using one. */
static bool liveResolution(SDL_Window *win, DisplayModeEntry *out) {
    const SDL_DisplayMode *m = win ? SDL_GetWindowFullscreenMode(win) : nullptr;
    if (m == nullptr) return false;
    out->w = m->w;
    out->h = m->h;
    out->refresh = m->refresh_rate;
    out->density = m->pixel_density;
    return true;
}

static void refreshList(SDL_Window *win) {
    s_dm.count = displayModeWindowList(win, s_dm.list, DISPLAY_MODE_LIST_MAX,
                                       &s_dm.desktopIdx, &s_dm.displayX,
                                       &s_dm.displayY);
    s_dm.listDisplay = win ? SDL_GetDisplayForWindow(win) : 0;
    s_dm.block = displayModeWindowResBlock(win);
}

/* The resolution shown when the choice is a resolution: the one the window
   uses, else the one last chosen, else the desktop's own, else the largest. */
static void seedStagedRes(SDL_Window *win) {
    DisplayModeEntry live;
    const DisplayModePrefs *inUse = displayModeWindowInUse();
    int idx = -1;
    if (liveResolution(win, &live)) {
        idx = displayModeFind(s_dm.list, s_dm.count, live.w, live.h, live.refresh);
    }
    if (idx < 0 && inUse->w > 0) {
        idx = displayModeFind(s_dm.list, s_dm.count, inUse->w, inUse->h,
                              inUse->refresh);
    }
    if (idx < 0) idx = s_dm.desktopIdx;
    if (idx < 0 && s_dm.count > 0) idx = 0;
    s_dm.stagedResSet = idx >= 0;
    if (idx >= 0) s_dm.stagedRes = s_dm.list[idx];
}

static const char *resLabel(int i, char *buf, size_t size) {
    return displayModeLabel(&s_dm.list[i],
                            i == s_dm.desktopIdx
                                ? langGetText(STR_DISPLAYMODE_DESKTOP_MARK)
                                : nullptr,
                            buf, size);
}

static void wrappedNote(const char *text) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 30.0f);
    ImGui::TextDisabled("%s", text);
    ImGui::PopTextWrapPos();
}

static langid blockReason(DisplayResBlock b) {
    switch (b) {
    case DISPLAY_RES_NO_MODES:  return STR_DISPLAYMODE_WHY_NO_MODES;
    case DISPLAY_RES_FIXED:     return STR_DISPLAYMODE_WHY_FIXED;
    case DISPLAY_RES_GAMESCOPE: return STR_DISPLAYMODE_WHY_GAMESCOPE;
    case DISPLAY_RES_MAC_MENUS: return STR_DISPLAYMODE_WHY_MAC;
    case DISPLAY_RES_OK:        break;
    }
    return STR_DISPLAYMODE_WHY_NO_MODES;
}

extern "C" void imguiDisplayModeGroup(SettingsRenderCtx *ctx) {
    if (!imguiDisplayModeOffered()) return;
    SDL_Window *win = sdl3DrawGetWindow();
    if (win == nullptr) return;

    const int frame = ImGui::GetFrameCount();
    const bool fresh = !s_dm.seen || frame != s_dm.lastFrame + 1;
    s_dm.seen = true;
    s_dm.lastFrame = frame;
    const DisplayChoice live = liveChoice(win);
    if (fresh || SDL_GetDisplayForWindow(win) != s_dm.listDisplay) {
        refreshList(win);
    }
    /* Opened, or changed from outside (Alt+Enter, the menus, the full
       screen map): the group shows the window as it is. */
    if (fresh || live != s_dm.liveSeen) {
        s_dm.staged = live;
        s_dm.liveSeen = live;
        seedStagedRes(win);
    }
    const bool resOffered = s_dm.block == DISPLAY_RES_OK && s_dm.count > 0;
    if (!resOffered && s_dm.staged == DISPLAY_CHOICE_RESOLUTION) {
        s_dm.staged = DISPLAY_CHOICE_DESKTOP;
    }

    ImGui::SeparatorText(langGetText(STR_DISPLAYMODE_HEADING));

    /* ---- Windowed, full screen, or full screen at a resolution ---- */
    const langid names[3] = { STR_DISPLAYMODE_WINDOWED, STR_DISPLAYMODE_DESKTOP,
                              STR_DISPLAYMODE_RESOLUTION };
    const float comboW = ImGui::GetFontSize() * 17.0f;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(langGetText(STR_DISPLAYMODE_MODE));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboW);
    if (ImGui::BeginCombo("##displayModeChoice", langGetText(names[s_dm.staged]))) {
        for (int i = 0; i < 3; i++) {
            const bool disabled = i == DISPLAY_CHOICE_RESOLUTION && !resOffered;
            if (ImGui::Selectable(langGetText(names[i]), s_dm.staged == i,
                                  disabled ? ImGuiSelectableFlags_Disabled : 0)) {
                s_dm.staged = (DisplayChoice)i;
                if (s_dm.staged == DISPLAY_CHOICE_RESOLUTION && !s_dm.stagedResSet) {
                    seedStagedRes(win);
                }
            }
        }
        ImGui::EndCombo();
    }
    imguiHelpTooltip(langGetText(STR_DISPLAYMODE_MODE_TIP));

    /* ---- The resolution, for the third ---- */
    if (s_dm.staged == DISPLAY_CHOICE_RESOLUTION && s_dm.stagedResSet) {
        char cur[96];
        int curIdx = displayModeFind(s_dm.list, s_dm.count, s_dm.stagedRes.w,
                                     s_dm.stagedRes.h, s_dm.stagedRes.refresh);
        if (curIdx >= 0) {
            resLabel(curIdx, cur, sizeof(cur));
        } else {
            displayModeLabel(&s_dm.stagedRes, nullptr, cur, sizeof(cur));
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(langGetText(STR_DISPLAYMODE_RES_LABEL));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(comboW);
        if (ImGui::BeginCombo("##displayModeRes", cur, ImGuiComboFlags_HeightLarge)) {
            for (int i = 0; i < s_dm.count; i++) {
                char label[96];
                ImGui::PushID(i);
                if (ImGui::Selectable(resLabel(i, label, sizeof(label)), i == curIdx)) {
                    s_dm.stagedRes = s_dm.list[i];
                }
                if (i == curIdx) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }

    /* ---- What the choice does here ---- */
    switch (s_dm.staged) {
    case DISPLAY_CHOICE_WINDOWED:
        wrappedNote(langGetText(STR_DISPLAYMODE_NOTE_WINDOWED));
        break;
    case DISPLAY_CHOICE_DESKTOP:
        wrappedNote(langGetText(STR_DISPLAYMODE_NOTE_DESKTOP));
        break;
    case DISPLAY_CHOICE_RESOLUTION:
        wrappedNote(langGetText(displayModeWindowResEffect() == DISPLAY_RES_SCALED
                                    ? STR_DISPLAYMODE_NOTE_SCALED
                                    : STR_DISPLAYMODE_NOTE_MONITOR));
        break;
    }
    if (!resOffered) {
        wrappedNote(langGetText(blockReason(s_dm.block)));
    }

    /* ---- Apply ---- */
    DisplayModeEntry liveRes;
    bool changed = s_dm.staged != live;
    if (!changed && s_dm.staged == DISPLAY_CHOICE_RESOLUTION && s_dm.stagedResSet) {
        changed = !liveResolution(win, &liveRes) ||
                  !displayModeSame(&liveRes, &s_dm.stagedRes);
    }
    const bool busy = displayKeepBoxActive(&s_dm.box) || s_dm.pending;
    ImGui::BeginDisabled(!changed || busy ||
                         (s_dm.staged == DISPLAY_CHOICE_RESOLUTION && !s_dm.stagedResSet));
    if (ImGui::Button(langGetText(STR_DISPLAYMODE_APPLY), ImVec2(dialogFontW(100.0f), 0))) {
        const bool liveOn = displayModeWindowIsFullScreen(win);
        const bool wantOn = s_dm.staged != DISPLAY_CHOICE_WINDOWED;
        DisplayModePrefs kind = *displayModeWindowInUse();
        if (s_dm.staged == DISPLAY_CHOICE_DESKTOP) {
            kind.kind = DISPLAY_KIND_DESKTOP;
        } else if (s_dm.staged == DISPLAY_CHOICE_RESOLUTION) {
            kind.kind = DISPLAY_KIND_RESOLUTION;
            kind.w = s_dm.stagedRes.w;
            kind.h = s_dm.stagedRes.h;
            kind.refresh = s_dm.stagedRes.refresh;
            kind.displayX = s_dm.displayX;
            kind.displayY = s_dm.displayY;
        }
        /* Windowed leaves the kind as it is, for Alt+Enter to come back to. */
        if (s_dm.staged != DISPLAY_CHOICE_WINDOWED) {
            s_dm.pending = true;
            s_dm.pendingKind = kind;
            s_dm.pendingIsRevert = false;
            s_dm.pendingIsTrial = displayChoiceNeedsKeep(s_dm.staged);
            if (s_dm.pendingIsTrial) {
                s_dm.trialKind = kind;
                s_dm.prevKind = *displayModeWindowInUse();
                s_dm.prevOn = liveOn;
            }
        }
        if (wantOn != liveOn) ctx->pendingFullScreen = wantOn ? 1 : 0;
    }
    ImGui::EndDisabled();
    imguiHandOnHover();
}

/* A revert: the kind goes back after the frame, and the full screen flag
   too when putFlagBack (not when the player changed it themselves while the
   box was up). */
static void revert(SettingsRenderCtx *ctx, SDL_Window *win, bool putFlagBack) {
    s_dm.pending = true;
    s_dm.pendingKind = s_dm.prevKind;
    s_dm.pendingIsTrial = false;
    s_dm.pendingIsRevert = true;
    if (putFlagBack && ctx != nullptr &&
        displayModeWindowIsFullScreen(win) != s_dm.prevOn) {
        ctx->pendingFullScreen = s_dm.prevOn ? 1 : 0;
    }
}

extern "C" void imguiDisplayModeKeepBox(SettingsRenderCtx *ctx) {
    if (!displayKeepBoxActive(&s_dm.box)) return;
    SDL_Window *win = sdl3DrawGetWindow();
    const Uint64 now = SDL_GetTicks();
    char title[160];
    SDL_snprintf(title, sizeof(title), "%s" KEEP_BOX_ID,
                 langGetText(STR_DISPLAYMODE_KEEP_TITLE));

    /* The window left the resolution while the box was up: Alt+Enter, the
       menus, the system, or SDL refusing the mode. The box goes, and the
       kind goes back; the flag stays as the player or the system left it. */
    if (s_dm.box.state == DISPLAY_KEEP_OPEN &&
        liveChoice(win) != DISPLAY_CHOICE_RESOLUTION) {
        displayKeepBoxCancel(&s_dm.box);
        if (ImGui::BeginPopupModal(title, nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoResize)) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        revert(ctx, win, false);
        return;
    }

    if (displayKeepBoxWantsOpen(&s_dm.box) && !ImGui::IsPopupOpen(KEEP_BOX_ID)) {
        ImGui::OpenPopup(title);
    }
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f,
                                   vp->Pos.y + vp->Size.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    DisplayKeepResult result = DISPLAY_KEEP_RESULT_NONE;
    if (ImGui::BeginPopupModal(title, nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoResize)) {
        DisplayKeepInput input = DISPLAY_KEEP_INPUT_NONE;
        MessageArgs args;
        SDL_zero(args);
        args.number = displayKeepBoxSecondsLeft(&s_dm.box, now);
        ImGui::TextUnformatted(langGetTextFmt(STR_DISPLAYMODE_KEEP_TEXT, &args));
        ImGui::Spacing();
        const float bw = dialogFontW(110.0f);
        if (ImGui::Button(langGetText(STR_DISPLAYMODE_KEEP), ImVec2(bw, 0))) {
            input = DISPLAY_KEEP_INPUT_KEEP;
        }
        imguiHandOnHover();
        ImGui::SameLine();
        /* Revert has the focus, so Enter or pad A on a screen the player
           cannot read goes back too. */
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        if (ImGui::Button(langGetText(STR_DISPLAYMODE_REVERT), ImVec2(bw, 0))) {
            input = DISPLAY_KEEP_INPUT_REVERT;
        }
        imguiHandOnHover();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            input = DISPLAY_KEEP_INPUT_REVERT;
        }
        result = displayKeepBoxStep(&s_dm.box, now, true, input);
        if (result != DISPLAY_KEEP_RESULT_NONE) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    } else {
        /* Not drawn: never opened yet (another box above it), or closed
           some other way, which the step counts as Revert. */
        result = displayKeepBoxStep(&s_dm.box, now, false, DISPLAY_KEEP_INPUT_NONE);
    }

    if (result == DISPLAY_KEEP_RESULT_KEEP) {
        displayModeWindowSave(&s_dm.trialKind);
    } else if (result == DISPLAY_KEEP_RESULT_REVERT) {
        revert(ctx, win, true);
    }
}

extern "C" bool imguiDisplayModeHasPending(void) {
    return s_dm.pending;
}

extern "C" bool imguiDisplayModeApplyPending(void) {
    if (!s_dm.pending) return false;
    s_dm.pending = false;
    SDL_Window *win = sdl3DrawGetWindow();
    displayModeWindowSet(win, &s_dm.pendingKind);
    if (s_dm.pendingIsTrial) {
        /* Not saved until Keep. A mode SDL would not set leaves the window
           at the desktop's own, which the box sees and reverts. */
        displayKeepBoxStart(&s_dm.box, SDL_GetTicks(), DISPLAY_KEEP_TIMEOUT_MS);
    } else if (!s_dm.pendingIsRevert) {
        /* The desktop's own needs no asking. */
        displayModeWindowSave(&s_dm.pendingKind);
    }
    return true;
}

extern "C" void imguiDisplayModeSurfaceRebuilt(void) {
    displayKeepBoxSurfaceRebuilt(&s_dm.box);
    s_dm.seen = false;
}

extern "C" void imguiDisplayModeDialogClosed(void) {
    SDL_Window *win = sdl3DrawGetWindow();
    if (displayKeepBoxCancel(&s_dm.box) == DISPLAY_KEEP_RESULT_REVERT) {
        displayModeWindowSet(win, &s_dm.prevKind);
        if (displayModeWindowIsFullScreen(win) != s_dm.prevOn) {
            windowFullScreenChoose(s_dm.prevOn);
        }
    }
    s_dm.pending = false;
    s_dm.seen = false;
}
