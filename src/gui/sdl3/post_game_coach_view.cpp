/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * post_game_coach_view.cpp — the words and marks of the Post-Game Coach's
 * pages on one player's own play (post_game_coach_view.h).
 */

#include <cmath>
#include <cstdio>

#include <SDL3/SDL.h>

#include "post_game_coach_view.h"

const char *coachClock(uint32_t ms) {
    static char buf[4][16];
    static int  next = 0;
    char *out = buf[next];
    next = (next + 1) % 4;
    unsigned secs = (unsigned)(ms / 1000u);
    snprintf(out, sizeof(buf[0]), "%u:%02u", secs / 60u, secs % 60u);
    return out;
}

void coachWrapped(const char *text) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

void coachWrappedColored(ImU32 col, const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    coachWrapped(text);
    ImGui::PopStyleColor();
}

void coachPushSmall(void) {
    ImGui::PushFont(NULL, ImGui::GetStyle().FontSizeBase * COACH_FONT_SMALL);
}

void coachChip(const char *text, ImU32 fill, ImU32 ink) {
    const float lineH = ImGui::GetTextLineHeight();
    coachPushSmall();
    ImVec2 sz = ImGui::CalcTextSize(text);
    ImGui::PopFont();
    const float padX = 4.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float top = p.y + (lineH - sz.y) * 0.5f - 1.0f;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (fill != 0) {
        dl->AddRectFilled(ImVec2(p.x, top), ImVec2(p.x + sz.x + padX * 2.0f, top + sz.y + 2.0f), fill, 3.0f);
    } else {
        dl->AddRect(ImVec2(p.x, top), ImVec2(p.x + sz.x + padX * 2.0f, top + sz.y + 2.0f), ink, 3.0f);
    }
    dl->AddText(NULL, ImGui::GetStyle().FontSizeBase * COACH_FONT_SMALL, ImVec2(p.x + padX, top + 1.0f), ink, text);
    ImGui::Dummy(ImVec2(sz.x + padX * 2.0f, lineH));
    ImGui::SameLine();
}

void coachTick(ImU32 col) {
    const float h = ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 pts[3] = { ImVec2(p.x + h * 0.15f, p.y + h * 0.52f), ImVec2(p.x + h * 0.40f, p.y + h * 0.78f),
                            ImVec2(p.x + h * 0.85f, p.y + h * 0.22f) };
    dl->AddPolyline(pts, 3, col, ImDrawFlags_None, SDL_max(2.0f, h * 0.12f));
}

void coachSelfFixText(const CoachItem *it, uint32_t clockMs, langid *title, char *body, size_t bodySz,
                      langid *tip) {
    MessageArgs args = {};
    langid b = 0;
    args.number = it->a;
    SDL_strlcpy(args.string2, coachClock(it->spanMs), sizeof(args.string2));
    *tip = 0;
    switch (it->kind) {
        case COACH_SELF_WATER:
            *title = STR_COACH_SELF_WATER_T; b = STR_COACH_SELF_WATER_B; *tip = STR_COACH_SELF_WATER_TIP;
            break;
        case COACH_SELF_REFUEL:
            *title = STR_COACH_SELF_REFUEL_T; b = STR_COACH_SELF_REFUEL_B; *tip = STR_COACH_SELF_REFUEL_TIP;
            break;
        case COACH_SELF_MANY:
            *title = STR_COACH_SELF_MANY_T; b = STR_COACH_SELF_MANY_B; *tip = STR_COACH_SELF_MANY_TIP;
            break;
        case COACH_SELF_NOTHING:
            *title = STR_COACH_SELF_NOTHING_T; b = STR_COACH_SELF_NOTHING_B; *tip = STR_COACH_SELF_NOTHING_TIP;
            break;
        case COACH_SELF_STAY:
            *title = STR_COACH_SELF_STAY_T; b = STR_COACH_SELF_STAY_B; *tip = STR_COACH_SELF_STAY_TIP;
            break;
        default:
            *title = STR_COACH_SELF_SOONER_T;
            b = it->variant ? STR_COACH_SELF_SOONER_B_NONE : STR_COACH_SELF_SOONER_B;
            break;
    }
    SDL_strlcpy(body, langGetTextFmt(b, &args), bodySz);
    if (it->kind == COACH_SELF_SOONER) return;
    args.number = it->b;
    SDL_strlcpy(args.string2, coachClock(it->atMs + clockMs), sizeof(args.string2));
    SDL_strlcat(body, " ", bodySz);
    SDL_strlcat(body, langGetTextFmt(it->b <= 1 ? STR_COACH_SELF_ONCE
                                      : it->kind == COACH_SELF_WATER ? STR_COACH_SELF_TIMES_FIRST
                                                                     : STR_COACH_SELF_TIMES, &args), bodySz);
}

const char *coachSelfWellText(const CoachItem *it) {
    MessageArgs args = {};
    langid id;
    SDL_strlcpy(args.string2, coachClock(it->spanMs), sizeof(args.string2));
    args.number = it->a;
    args.number2 = it->b;
    switch (it->kind) {
        case COACH_SELF_WELL_KILLS:  id = STR_COACH_SELF_W_KILLS; break;
        case COACH_SELF_WELL_PICKUP:
            id = it->a == it->b ? STR_COACH_SELF_W_PICKUP_ALL : STR_COACH_SELF_W_PICKUP;
            break;
        case COACH_SELF_WELL_STEALS: id = STR_COACH_SELF_W_STEALS; break;
        case COACH_SELF_WELL_LIFE:   id = STR_COACH_SELF_W_LIFE; break;
        default:                     id = STR_COACH_SELF_W_START; break;
    }
    return langGetTextFmt(id, &args);
}

void coachDrawFix(langid title, const char *body, langid tip) {
    coachChip(langGetText(STR_COACH_PAGE_FIX), COACH_COL_FIX, IM_COL32(255, 255, 255, 255));
    coachWrapped(langGetText(title));
    coachWrappedColored(ImGui::GetColorU32(ImGuiCol_TextDisabled), body);
    if (tip != 0) {
        ImGui::Spacing();
        coachChip(langGetText(STR_COACH_PAGE_TRY), 0, COACH_COL_MID);
        coachWrappedColored(COACH_COL_MID, langGetText(tip));
    }
}

/* Points round each ring: enough to look round when the reel is close in. */
static const int COACH_RING_POINTS = 48;

bool coachMarkRing(ImDrawList *dl, CoachMapToScreen place, float cx, float cy, float radius, ImU32 line,
                   float thick, ImU32 fill) {
    ImVec2 pts[COACH_RING_POINTS];
    for (int i = 0; i < COACH_RING_POINTS; i++) {
        const float a = (float)i * 6.2831853f / (float)COACH_RING_POINTS;
        if (!place(cx + radius * cosf(a), cy + radius * sinf(a), &pts[i])) return false;
    }
    if (fill != 0) dl->AddConvexPolyFilled(pts, COACH_RING_POINTS, fill);
    dl->AddPolyline(pts, COACH_RING_POINTS, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, thick + 2.0f);
    dl->AddPolyline(pts, COACH_RING_POINTS, line, ImDrawFlags_Closed, thick);
    return true;
}

void coachSelfDrawReach(ImDrawList *dl, CoachMapToScreen place, const CoachRound *g, const CoachItem *it) {
    const CoachSelfThing *t = &g->self.fix[it->kind < COACH_SELF_COUNT ? it->kind : 0];
    for (int i = 0; i < t->nPills && i < COACH_SELF_PILLS_MAX; i++) {
        coachMarkRing(dl, place, (float)t->pillX[i] + 0.5f, (float)t->pillY[i] + 0.5f, (float)g->pillRange,
                      IM_COL32(232, 84, 72, 200), 2.0f, IM_COL32(232, 84, 72, 24));
    }
}
