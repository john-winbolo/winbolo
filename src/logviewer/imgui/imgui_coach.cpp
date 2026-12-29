/*
 * imgui_coach.cpp - the Log Viewer's Post-Game Coach panel
 *
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pick a player of the recording and read what cost them most and what they
 * did well: the pages the lobby's coach shows a player after a round
 * (post_game_coach_view.h). Turning to a page, or picking a player, moves
 * playback to just before that page's moment and puts its place in the
 * middle of the map.
 *
 * The numbers are post_game_coach.c's, worked out from the open log's whole
 * file when the panel first shows it and again for each player picked. A
 * recording the coach has no numbers for says why.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_coach.h"
#include "imgui_context.h"
#include "imgui_dock.h"
#include "imgui_game_viewport.h"
#include "imgui_main_menu.h"
#include "../lv_host_dock.h"
#include "../platform/platform_config.h"
#include "../../bolo/public/post_game_coach.h"
#include "../../bolo/public/word_filter.h"
#include "../../gui/lang.h"
#include "../../gui/sdl3/post_game_coach_view.h"

extern "C" {
    /* As in blocks.h, which brings in backend.h's types. */
    int lv_blocksGetSource(const char **path, const uint8_t **data, size_t *len);
    uint32_t lv_screenGameStartMs(void);
    uint32_t lv_screenWindowStartMs(void);
    uint32_t lv_screenGetTimeRunning(void);
    void lv_windowCentreOnEvent(uint32_t ms, int hasCell, int mapX, int mapY, int team);
    void lv_windowPlay(void);
    void lv_screenSelectTank(int slot);
    void lv_clientMutexWaitFor(void);
    void lv_clientMutexRelease(void);
    float lv_drawGetZoomLevel(void);
    int lv_drawGetZoomStepCount(void);
    float lv_drawGetZoomStepValue(int index);
}

#define COACH_DEFAULT_W 400.0f
#define COACH_DEFAULT_H 260.0f

/* Squares across the map's shorter side when a page is turned to. A map
 * already closer in than that keeps its zoom. */
#define COACH_PLACE_SQUARES 24
#define COACH_TILE_PX       16

/* How long after a page's moment its marks stay on the map. */
#define COACH_MARKS_AFTER_MS 3000u

static CoachRound *s_round = nullptr;   /* NULL until worked out for this log */
static CoachPages  s_pages;
static int         s_page = 0;
static int         s_slot = -1;         /* the player picked; -1 for the panel's own choice */
static bool        s_shown = false;     /* the panel drew a page this frame */

extern "C" void lv_imgui_coach_log_opened(void) {
    free(s_round);
    s_round = nullptr;
    s_slot = -1;
    s_page = 0;
}

/* Works out the round for the player in slot (-1: the first with a tank). */
static void derive(int slot) {
    const char    *path = nullptr;
    const uint8_t *data = nullptr;
    void          *file = nullptr;
    size_t         len = 0;
    CoachOptions   opt = {};

    if (s_round == nullptr) s_round = (CoachRound *)calloc(1, sizeof(*s_round));
    if (s_round == nullptr) return;
    memset(s_round, 0, sizeof(*s_round));
    s_round->fail = COACH_FAIL_FORMAT;
    if (lv_blocksGetSource(&path, &data, &len) != 0 && data == nullptr && path != nullptr) {
        file = SDL_LoadFile(path, &len);
        data = (const uint8_t *)file;
    }
    if (data != nullptr) {
        opt.bySlot = true;
        opt.slot = slot;
        coachRoundFromWbv(data, len, &opt, s_round);
    }
    SDL_free(file);
    s_page = 0;
    coachSelfPagesBuild(s_round, &s_pages);
    if (s_round->fail == COACH_OK) s_slot = s_round->self.slot;
}

/* The player to start with: the user themselves when they were in the
 * round, else the first person, else the first with a tank. */
static void deriveFirst(void) {
    char me[64] = "";
    int  person = -1;
    derive(-1);
    if (s_round == nullptr || s_round->fail != COACH_OK) return;
    lv_platform_config_get_string("SETTINGS", "Player Name", "", me, sizeof(me));
    for (int i = 0; i < COACH_SLOTS; i++) {
        const CoachPlayer *pl = &s_round->players[i];
        if (!pl->present || pl->isBot) continue;
        if (person < 0) person = i;
        if (me[0] != '\0' && strncmp(pl->name, me, sizeof(pl->name) - 1) == 0) {
            person = i;
            break;
        }
    }
    if (person >= 0 && person != s_slot) derive(person);
}

/* Pages: the fixes, then one for what went well. */
static int pageCount(void) {
    return s_pages.nFix + (s_pages.nWell > 0 ? 1 : 0);
}

static const CoachItem *pageFix(void) {
    return s_page < s_pages.nFix ? &s_pages.fix[s_page] : nullptr;
}

/* What the page plays: its fix, or the first thing that went well with a
 * moment of its own. */
static const CoachItem *pageMoment(void) {
    if (pageFix() != nullptr) return pageFix()->ms != COACH_NONE_MS ? pageFix() : nullptr;
    for (int i = 0; i < s_pages.nWell; i++) {
        if (s_pages.well[i].ms != COACH_NONE_MS) return &s_pages.well[i];
    }
    return nullptr;
}

/* Playback to just before it happened, with its place in the middle of the
 * map, and playing. */
static void watch(const CoachItem *it) {
    if (it == nullptr || it->ms == COACH_NONE_MS) return;
    const bool placed = it->x > 0 && it->y > 0;
    if (placed) {
        float x, y, w, h;
        int   step = 0;
        lvHostVisibleMap(&x, &y, &w, &h);
        const float side = w < h ? w : h;
        for (int i = 0; i < lv_drawGetZoomStepCount(); i++) {
            if (COACH_PLACE_SQUARES * COACH_TILE_PX * lv_drawGetZoomStepValue(i) <= side) step = i;
        }
        if (lv_drawGetZoomStepValue(step) > lv_drawGetZoomLevel()) lv_imgui_zoom_at_center(step);
    }
    lv_windowCentreOnEvent(lv_screenGameStartMs() + it->ms, placed ? 1 : 0, it->x, it->y, -1);
    /* The Tank panel shows the player the page is about. */
    lv_clientMutexWaitFor();
    lv_screenSelectTank(s_slot);
    lv_clientMutexRelease();
    lv_windowPlay();
}

static langid failText(int fail) {
    switch (fail) {
        case COACH_FAIL_NO_TRACK:    return STR_LV_COACH_NO_TRACK;
        case COACH_FAIL_NOT_CLASSIC: return STR_LV_COACH_NOT_CLASSIC;
        case COACH_FAIL_SIDES:
        case COACH_FAIL_VIEWER:      return STR_LV_COACH_SIDES;
        case COACH_FAIL_SHORT:       return STR_LV_COACH_SHORT;
        default:                     return STR_LV_COACH_UNREADABLE;
    }
}

static void playerName(int slot, char *out, size_t len) {
    char shown[COACH_NAME_LEN];
    wordFilterApply(s_round->players[slot].name, shown, sizeof(shown));
    snprintf(out, len, "%s%s", shown, s_round->players[slot].isBot ? " (bot)" : "");
}

/* The list of players, one side and then the other. True when another was
 * picked. */
static bool playerCombo(void) {
    char name[COACH_NAME_LEN + 8];
    int  pick = -1, firstSide = -1;

    playerName(s_slot, name, sizeof(name));
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (!ImGui::BeginCombo("##coachPlayer", name, ImGuiComboFlags_HeightLargest)) return false;
    /* The sides are counted from the player picked, so the order is by the
       side of the first player: it stays the same whoever is picked. */
    for (int i = 0; i < COACH_SLOTS && firstSide < 0; i++) {
        if (s_round->players[i].present) firstSide = s_round->players[i].side;
    }
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) ImGui::Separator();
        for (int i = 0; i < COACH_SLOTS; i++) {
            const CoachPlayer *pl = &s_round->players[i];
            if (!pl->present || (pl->side == firstSide) != (pass == 0)) continue;
            playerName(i, name, sizeof(name));
            ImGui::PushID(i);
            if (ImGui::Selectable(name, i == s_slot)) pick = i;
            if (i == s_slot) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
    }
    ImGui::EndCombo();
    if (pick < 0 || pick == s_slot) return false;
    derive(pick);
    return true;
}

static void drawWell(void) {
    coachWrappedColored(COACH_COL_GOOD, langGetText(STR_COACH_PAGE_LABEL_WELL));
    const float tickW = ImGui::GetTextLineHeight() + 4.0f;
    for (int i = 0; i < s_pages.nWell; i++) {
        const CoachItem *it = &s_pages.well[i];
        const char *text = coachSelfWellText(it);
        coachTick(COACH_COL_GOOD);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + tickW);
        if (it->ms == COACH_NONE_MS) {
            coachWrapped(text);
            continue;
        }
        ImGui::PushID(i);
        if (ImGui::Selectable(text)) watch(it);
        ImGui::PopID();
    }
}

static void drawPages(void) {
    const int n = pageCount();
    int       turn = 0;

    if (s_page >= n) s_page = n > 0 ? n - 1 : 0;
    ImGui::Spacing();
    if (n == 0) {
        coachWrapped(langGetText(STR_COACH_SELF_NOTHING_BIG));
    } else {
        /* Above the words, so the buttons stay put from page to page. */
        ImGui::BeginDisabled(s_page == 0);
        if (ImGui::Button(langGetText(STR_COACH_PAGE_BACK))) turn = -1;
        ImGui::EndDisabled();
        ImGui::SameLine();
        {
            MessageArgs args = {};
            args.number = s_page + 1;
            args.number2 = n;
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(langGetTextFmt(STR_COACH_PAGE_PAGE_OF, &args));
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(s_page >= n - 1);
        if (ImGui::Button(langGetText(STR_COACH_PAGE_NEXT))) turn = 1;
        ImGui::EndDisabled();
        if (pageMoment() != nullptr) {
            ImGui::SameLine();
            if (ImGui::Button(langGetText(STR_COACH_PAGE_REPLAY))) watch(pageMoment());
        }
        ImGui::Spacing();
        if (pageFix() != nullptr) {
            langid title = 0, tip = 0;
            char   body[400];
            /* The page's time is the one the Controls panel shows there. */
            coachSelfFixText(pageFix(), lv_screenGameStartMs() - lv_screenWindowStartMs(), &title, body,
                             sizeof(body), &tip);
            coachDrawFix(title, body, tip);
        } else {
            drawWell();
        }
    }
    if (!s_round->self.hasArmour) {
        ImGui::Spacing();
        coachPushSmall();
        coachWrappedColored(ImGui::GetColorU32(ImGuiCol_TextDisabled), langGetText(STR_LV_COACH_NO_ARMOUR));
        ImGui::PopFont();
    }
    if (turn != 0) {
        s_page += turn;
        watch(pageMoment());
    }
}

extern "C" void lv_imgui_coach_window(bool loaded) {
    s_shown = false;
    if (!lv_g_show_coach_window) return;
    {
        const bool toDefault = lv_g_reset_window_positions || lv_imgui_dock_take_float_reset("###coach");
        const ImGuiCond cond = toDefault ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
        /* The top left corner of the map, clear of the sidebars. */
        int left = 0, top = 0;
        lv_imgui_dock_margins(&left, &top, nullptr, nullptr);
        ImGui::SetNextWindowSize(ImVec2(COACH_DEFAULT_W, COACH_DEFAULT_H), cond);
        ImGui::SetNextWindowPos(ImVec2((float)left + 10.0f, lv_imgui_get_menu_bar_height() + (float)top + 10.0f),
                                cond);
    }
    char title[128];
    snprintf(title, sizeof(title), "%s###coach", langGetText(STR_COACH_BTN));
    if (ImGui::Begin(title, &lv_g_show_coach_window, ImGuiWindowFlags_NoCollapse)) {
        lv_imgui_keep_window_on_screen();
        if (!loaded) {
            coachWrapped(langGetText(STR_LV_COACH_NO_LOG));
        } else {
            if (s_round == nullptr) deriveFirst();
            if (s_round == nullptr || s_round->fail != COACH_OK) {
                coachWrapped(langGetText(failText(s_round != nullptr ? (int)s_round->fail : (int)COACH_FAIL_MEMORY)));
            } else {
                s_shown = true;
                if (playerCombo()) watch(pageMoment());
                if (s_round->fail == COACH_OK) drawPages();
            }
        }
    }
    ImGui::End();
}

static bool toScreen(float mapX, float mapY, ImVec2 *out) {
    return lv_imgui_game_viewport_map_to_screen(mapX, mapY, &out->x, &out->y);
}

extern "C" void lv_imgui_coach_draw_marks(void) {
    if (!s_shown || s_round == nullptr || s_round->fail != COACH_OK) return;
    const CoachItem *it = pageFix();
    if (it == nullptr || it->ms == COACH_NONE_MS) return;
    const uint32_t start = lv_screenGameStartMs(), now = lv_screenGetTimeRunning();
    if (now + 1000u < start + it->ms || now > start + it->atMs + COACH_MARKS_AFTER_MS) return;
    coachSelfDrawReach(ImGui::GetBackgroundDrawList(), toScreen, s_round, it);
}
