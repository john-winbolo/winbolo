/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * imgui_report_player.cpp - Report, beside Block. See imgui_report_player.h.
 *
 * Sizes are in font units (em), so the window follows the UI scale and the
 * Steam Deck's larger font: 24 em wide (less on a narrow screen), the reason
 * buttons one per line across it, each at least 1.6 frames tall and 44 pt
 * where fingers touch it.
 */

#include "imgui_report_player.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"   /* SetKeyOwner, PushOverrideID */

extern "C" {
#include "global.h"
#include "client_sim.h"
#include "client_net.h"       /* clientSimGetWbnServerKey */
#include "player_flags.h"
#include "../../lang.h"
#include "../../ui_mode.h"
#include "../sdl3imgui.h"     /* sdl3ImguiPlayerSavedMutes, SAVED_MUTE_ALL */
#include "../../../client_frontend/report_link.h"
}

#include "imgui_dialog_utils.h"    /* imguiOpenUrl, imguiHandOnHover, BOLO_MOBILE */
#include "imgui_mute_widgets.h"    /* imguiPushDangerButton */
#include "imgui_server_address.h"  /* guiServerDisplayAddress / Token */
#include "../players_panel.h"      /* sdl3ImguiPanelSlots, sdl3ImguiPanelUiScale */

/* The version the form is told: the one the About box shows. */
#if defined(WINBOLO_DISPLAY_VERSION)
#define REPORT_CLIENT_VERSION WINBOLO_DISPLAY_VERSION
#elif defined(WINBOLO_VERSION)
#define REPORT_CLIENT_VERSION WINBOLO_VERSION
#else
#define REPORT_CLIENT_VERSION ""
#endif

/* The bits that say who a slot holds, as the panel's open row keeps them:
 * Block from this window acts on the slot only while the same player is in
 * it. */
#define REPORT_WHO_FLAGS (PLAYER_FLAG_BOT | PLAYER_FLAG_WBN_VERIFIED)

typedef enum {
    REPORT_STAGE_CLOSED = 0,
    REPORT_STAGE_CHOOSE,     /* the reasons */
    REPORT_STAGE_OPENED,     /* the form went to the browser */
    REPORT_STAGE_FAILED      /* the browser could not be started */
} ReportStage;

static struct {
    ReportStage  stage;
    bool         pendingOpen;     /* OpenPopup on the next render */
    bool         focusFirst;      /* put the focus on the first button */
    bool         blockFailed;     /* the saved list had no room */
    ImGuiContext *ctx;            /* the context Report was pressed in */
    ImGuiID      popupId;         /* the window in that context's open popups */
    int          lastFrame;       /* that context's frame it was last drawn in */
    int          slot;
    /* Who the slot held, as the player mirror Block acts through names
     * them, so Block lands only on the same player. */
    char         whoName[PLAYER_NAME_LEN];
    uint8_t      whoFlags;
    char         name[PLAYER_NAME_LEN];   /* as the row showed it */
    bool         verified;
    char         serverKey[64];
    char         hostPort[320];
    char         map[MAP_STR_SIZE * 4];
    int64_t      when;
    /* When B or Escape last closed the window, for reportPlayerTakeCancel. */
    uint64_t     cancelledAt;
} s_report;

static const char *kPopupId = "###wbReportPlayer";

void reportPlayerStart(ClientSim *cs, int slot, const char *name,
                       bool verifiedShown) {
    if (!cs || slot < 0 || slot >= MAX_TANKS) return;
    memset(&s_report, 0, sizeof(s_report));
    s_report.slot = slot;
    PlayersPanelSlot slots[PANEL_SLOTS];
    sdl3ImguiPanelSlots(slots);
    if (slots[slot].enabled && slots[slot].name) {
        SDL_strlcpy(s_report.whoName, slots[slot].name, sizeof(s_report.whoName));
        s_report.whoFlags = (uint8_t)(slots[slot].flags & REPORT_WHO_FLAGS);
    } else {
        /* Nobody Block could act on: the window does not offer it. */
        s_report.whoFlags = 0xFF;
    }
    SDL_strlcpy(s_report.name, name ? name : "", sizeof(s_report.name));
    s_report.verified = verifiedShown;

    /* The server: none in a single-player game. Otherwise the WinBolo.net
     * key when the game is listed there, and the address as the lobby and
     * Network Information show it (the hostname when one has been looked
     * up), which the form takes when there is no key. */
    if (!clientSimIsSinglePlayer(cs)) {
        clientSimGetWbnServerKey(cs, s_report.serverKey, sizeof(s_report.serverKey));
        char ip[BOLO_ADDR_STR_LEN];
        unsigned port = 0;
        if (guiServerDisplayAddress(cs, ip, sizeof(ip), &port)) {
            guiServerAddressToken(cs, ip, port, s_report.hostPort,
                                  sizeof(s_report.hostPort));
        }
    }
    const char *mapName = clientSimGetMapName(cs);
    SDL_strlcpy(s_report.map, mapName ? mapName : "", sizeof(s_report.map));
    s_report.when = (int64_t)time(NULL);

    s_report.stage = REPORT_STAGE_CHOOSE;
    s_report.pendingOpen = true;
    s_report.focusFirst = true;
    s_report.ctx = ImGui::GetCurrentContext();
    s_report.lastFrame = ImGui::GetFrameCount();
}

void reportPlayerClose(void) {
    if (s_report.stage == REPORT_STAGE_CLOSED) return;
    s_report.stage = REPORT_STAGE_CLOSED;
    s_report.pendingOpen = false;
    /* ImGui keeps a popup open until it is closed, drawn or not, and an open
     * one makes the lobby ignore Escape: take it out of its context's list.
     * Nothing is drawing it here, so there is no focus to hand back. */
    if (s_report.ctx == NULL || s_report.popupId == 0) return;
    ImGuiContext *cur = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(s_report.ctx);
    const ImVector<ImGuiPopupData> &open = s_report.ctx->OpenPopupStack;
    for (int n = 0; n < open.Size; n++) {
        if (open[n].PopupId == s_report.popupId) {
            ImGui::ClosePopupToLevel(n, false);
            break;
        }
    }
    ImGui::SetCurrentContext(cur);
}

void reportPlayerCloseIfNotDrawn(void) {
    if (s_report.stage == REPORT_STAGE_CLOSED || s_report.ctx == NULL) return;
    /* Drawn once a frame while its list is on screen: the frame it was
     * started or last drawn in, or the one after, and it is still there. */
    if (s_report.ctx->FrameCount - s_report.lastFrame > 1) reportPlayerClose();
}

bool reportPlayerIsOpen(void) {
    reportPlayerCloseIfNotDrawn();
    return s_report.stage != REPORT_STAGE_CLOSED;
}

bool reportPlayerTakeCancel(void) {
    if (reportPlayerIsOpen()) return true;
    if (s_report.cancelledAt != 0 &&
        SDL_GetTicks() - s_report.cancelledAt < 250) {
        s_report.cancelledAt = 0;
        return true;
    }
    s_report.cancelledAt = 0;
    return false;
}

/* Builds the form's address for `reason` and hands it to the browser. */
static bool openReportForm(ReportReason reason) {
    ReportLinkFields f;
    memset(&f, 0, sizeof(f));
    f.player = s_report.name;
    f.verified = s_report.verified;
    f.serverKey = s_report.serverKey;
    f.serverHostPort = s_report.hostPort;
    f.map = s_report.map;
    f.when = s_report.when;
    f.platform = reportLinkPlatform(uiModeIsSteamDeckHardware());
    f.version = REPORT_CLIENT_VERSION;
    f.reason = reason;
    char url[REPORT_LINK_BUF_SIZE];
    if (reportLinkBuild(&f, url, sizeof(url)) == 0) return false;
    /* SDL_OpenURL: the system's opener on the desktop and phones, and a new
     * tab on the web (window.open with _blank), so the game stays open. */
    return imguiOpenUrl(url);
}

/* Whether the slot still holds the player Report was pressed for. */
static bool sameWhoInSlot(void) {
    PlayersPanelSlot slots[PANEL_SLOTS];
    sdl3ImguiPanelSlots(slots);
    const PlayersPanelSlot *o = &slots[s_report.slot];
    return o->enabled && o->name && strcmp(o->name, s_report.whoName) == 0 &&
           (uint8_t)(o->flags & REPORT_WHO_FLAGS) == s_report.whoFlags;
}

static void closeReport(void) {
    ImGui::CloseCurrentPopup();
    s_report.stage = REPORT_STAGE_CLOSED;
}

/* A button across the window, tall enough for a finger on a touch layout. */
static bool wideButton(const char *label, float h) {
    const bool pressed = ImGui::Button(label, ImVec2(-FLT_MIN, h));
    imguiHandOnHover();
    return pressed;
}

void reportPlayerRender(ClientSim *cs) {
    /* The list it was opened from went away for a while (the game started,
     * the lobby came back, the panel was closed): it does not come back
     * with that list, for a player who may no longer be there. */
    reportPlayerCloseIfNotDrawn();
    if (s_report.stage == REPORT_STAGE_CLOSED) return;
    if (ImGui::GetCurrentContext() != s_report.ctx) return;
    s_report.lastFrame = ImGui::GetFrameCount();

    /* One ID for the window wherever it is drawn from. */
    ImGui::PushOverrideID(ImHashStr("wbReportPlayer"));
    s_report.popupId = ImGui::GetID(kPopupId);
    if (s_report.pendingOpen) {
        ImGui::OpenPopup(kPopupId);
        s_report.pendingOpen = false;
    }

    const float em = ImGui::GetFontSize();
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    float w = em * 24.0f;
    if (w > vp->WorkSize.x * 0.92f) w = vp->WorkSize.x * 0.92f;
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0.0f), ImVec2(w, FLT_MAX));
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));

    MessageArgs args = {};
    SDL_strlcpy(args.playerName, s_report.name, sizeof(args.playerName));
    char title[160];
    snprintf(title, sizeof(title), "%s%s",
             langGetTextFmt(STR_REPORT_TITLE, &args), kPopupId);

    if (!ImGui::BeginPopupModal(title, NULL,
                                ImGuiWindowFlags_AlwaysAutoResize |
                                ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoSavedSettings)) {
        /* Closed from outside (another modal took its place). */
        s_report.stage = REPORT_STAGE_CLOSED;
        ImGui::PopID();
        return;
    }

    /* B and Escape close it. The keys are then locked for the rest of the
     * frame, so the same press does not also ask to leave the lobby; the
     * game window's own B and Escape, which close the players panel's row
     * and then the panel, run in another ImGui context and ask
     * reportPlayerTakeCancel instead. */
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        const ImGuiID owner = ImGui::GetID("##reportCancel");
        ImGui::SetKeyOwner(ImGuiKey_Escape, owner, ImGuiInputFlags_LockThisFrame);
        ImGui::SetKeyOwner(ImGuiKey_GamepadFaceRight, owner,
                           ImGuiInputFlags_LockThisFrame);
        closeReport();
        s_report.cancelledAt = SDL_GetTicks();
        ImGui::EndPopup();
        ImGui::PopID();
        return;
    }

    float btnH = ImGui::GetFrameHeight() * 1.6f;
    if (uiModeIsTablet() || BOLO_MOBILE) {
        const float touchH = 44.0f * sdl3ImguiPanelUiScale();
        if (touchH > btnH) btnH = touchH;
    }
    const float gap = em * 0.35f;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(ImGui::GetStyle().ItemSpacing.x, gap));
    ImGui::PushTextWrapPos(0.0f);

    auto takeFocus = [&]() {
        if (s_report.focusFirst) {
            ImGui::SetKeyboardFocusHere();
            s_report.focusFirst = false;
        }
    };

    if (s_report.stage == REPORT_STAGE_CHOOSE) {
        ImGui::TextUnformatted(langGetText(STR_REPORT_PICK_REASON));
        ImGui::Spacing();
        static const struct { langid label; ReportReason reason; } kReasons[] = {
            { STR_REPORT_REASON_CHAT,     REPORT_REASON_CHAT },
            { STR_REPORT_REASON_VOICE,    REPORT_REASON_VOICE },
            { STR_REPORT_REASON_NAME,     REPORT_REASON_NAME },
            { STR_REPORT_REASON_CHEATING, REPORT_REASON_CHEATING },
            { STR_REPORT_REASON_OTHER,    REPORT_REASON_OTHER },
        };
        ReportReason picked = REPORT_REASON_NONE;
        for (size_t i = 0; i < sizeof(kReasons) / sizeof(kReasons[0]); i++) {
            char label[96];
            snprintf(label, sizeof(label), "%s##reason%u",
                     langGetText(kReasons[i].label), (unsigned)i);
            takeFocus();
            if (wideButton(label, btnH)) picked = kReasons[i].reason;
        }
        ImGui::Separator();
        if (wideButton(langGetText(STR_CANCEL), btnH)) {
            closeReport();
        } else if (picked != REPORT_REASON_NONE) {
            s_report.stage = openReportForm(picked) ? REPORT_STAGE_OPENED
                                                    : REPORT_STAGE_FAILED;
            s_report.focusFirst = true;
        }
    } else {
        if (s_report.stage == REPORT_STAGE_OPENED) {
            ImGui::TextUnformatted(langGetText(STR_REPORT_OPENED));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
            ImGui::TextUnformatted(langGetText(STR_REPORT_OPEN_FAILED));
            ImGui::PopStyleColor();
        }
        ImGui::Spacing();

        /* Block, offered while the same player is still in the game and not
         * blocked already. Never done without the press. */
        if (sameWhoInSlot()) {
            const unsigned saved =
                sdl3ImguiPlayerSavedMutes((unsigned char)s_report.slot);
            if ((saved & SAVED_MUTE_ALL) == SAVED_MUTE_ALL) {
                ImGui::TextDisabled("%s", langGetText(STR_REPORT_BLOCKED));
            } else {
                ImGui::TextDisabled("%s", langGetText(STR_REPORT_SUGGEST_BLOCK));
                takeFocus();
                imguiPushDangerButton();
                if (wideButton(langGetText(STR_BLOCKED_BLOCK), btnH)) {
                    s_report.blockFailed = !sdl3ImguiSetPlayerSavedMute(
                        cs, (unsigned char)s_report.slot, SAVED_MUTE_ALL, true);
                    /* The button goes once they are blocked: the focus
                     * moves on to Close. */
                    if (!s_report.blockFailed) s_report.focusFirst = true;
                }
                imguiPopButtonColours();
                if (s_report.blockFailed) {
                    ImGui::PushStyleColor(ImGuiCol_Text,
                                          ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
                    ImGui::TextUnformatted(langGetText(STR_BLOCKED_LIST_FULL));
                    ImGui::PopStyleColor();
                }
            }
            ImGui::Spacing();
        }
        takeFocus();
        if (wideButton(langGetText(STR_CLOSE), btnH)) closeReport();
    }

    ImGui::PopTextWrapPos();
    ImGui::PopStyleVar();
    ImGui::EndPopup();
    ImGui::PopID();
}
