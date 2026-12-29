/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lobby_gameplan.cpp — the recap's Game plan: a few short coach pages, each
 * one thing that cost the round or went well with the replay at its moment,
 * and the numbers behind them.
 *
 * The numbers are game_plan.c's, worked out from the round's recording: the
 * same bytes the replay reel plays. lobbyRenderReel hands a copy over as it
 * opens the reel (lobbyGamePlanFeed) and a worker thread reads it, so the
 * frame that opens the recap does not wait. The plan belongs to the summary
 * on screen and goes when the reel does (lobbyGamePlanReset, from
 * lobbyReelEnd).
 *
 * The recap has one "Game plan" button, and the plan is a popup of its own.
 * It opens on the coach: a page for each of the few things game_plan_coach.c
 * ranked as having cost the round most, with Back and Next, and what went
 * well. "See the numbers" swaps the coach for the views of numbers, which
 * have a button for each view along the top. The round's reel is on the
 * left either way. There is one embedded viewer and the recap's reel is it,
 * so while the popup is up the reel is drawn here and not in the recap
 * (lobbyReelRenderForGamePlan); a coach page moves it to its moment and
 * place as the page is turned to, and draws its marks over the picture.
 * There is no plan, and so no button, for a spectator, an open game, a
 * scenario's round, or a round that was not between two sides.
 */

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif

#include <SDL3/SDL.h>

#include "imgui.h"
#include "lobby_internal.h"
#include "lobby_gameplan.h"
#include "../../wb_theme.h"
#include "../dialog_footer.h"  /* WBUI::DialogFooter — the Close row and its Esc binding */

#include "client_sim.h"
#include "../../../../bolo/public/game_plan.h"
#include "../../../lang.h"

#if BOLO_LOBBY_REEL

/* Where the bands of winning sides are read from. */
static const char *const GAMEPLAN_BANDS_PATH = "data/gameplan_bands.txt";

/* Your side and theirs, as the reel draws them. */
static const ImU32 GP_COL_YOURS  = IM_COL32(96, 200, 112, 255);
static const ImU32 GP_COL_THEIRS = IM_COL32(228, 96, 84, 255);
static const ImU32 GP_COL_OPEN   = IM_COL32(74, 98, 132, 255);
static const ImU32 GP_COL_WAR    = IM_COL32(150, 112, 52, 255);
static const ImU32 GP_COL_CLOSED = IM_COL32(132, 66, 74, 255);
static const ImU32 GP_COL_GOOD   = IM_COL32(96, 200, 112, 255);
static const ImU32 GP_COL_BAD    = IM_COL32(236, 150, 72, 255);
static const ImU32 GP_COL_MID    = IM_COL32(200, 200, 120, 255);
static const ImU32 GP_COL_LOST   = IM_COL32(232, 84, 72, 255);
static const ImU32 GP_COL_FIX    = IM_COL32(200, 56, 48, 255);

/* Text sizes against the style's own: the headline and the small print. */
static const float GP_FONT_BIG   = 1.6f;
static const float GP_FONT_SMALL = 0.85f;

enum GamePlanView { GP_VIEW_ROUND = 0, GP_VIEW_SPIKES, GP_VIEW_STAGES };

enum GamePlanStatus { GP_STATUS_NONE = 0, GP_STATUS_WORKING, GP_STATUS_READY };

struct GamePlanState {
    std::atomic<int> status{GP_STATUS_NONE};
#ifndef __EMSCRIPTEN__
    std::thread      worker;
#endif
    uint8_t         *bytes = nullptr;   /* the worker's own copy of the recording */
    size_t           len = 0;
    char             viewer[64] = "";
    GamePlan        *plan = nullptr;    /* written by the worker, read once status is READY */
    bool             wantOpen = false;  /* the recap's button was pressed */
    bool             open = false;      /* the popup is up, and has the reel */
    int              view = GP_VIEW_ROUND;
    bool             numbers = false;   /* the views of numbers are up, not the coach */
    GamePlanCoach    coach = {};        /* the coach's pages, worked out as the popup opens */
    int              page = 0;          /* the coach's page showing */
    int              seekedPage = -1;   /* the page the reel was last moved for */
    int              well = -1;         /* on the What went well page, the line the reel shows */
    ImVec2           reelRect = {};     /* the reel's size in the popup on the last frame */
    float            underExtra = 0.0f; /* what the column under the reel took past its estimate */
    bool             reelResized = false; /* it changed size this frame */
    int              stage = -1;        /* the one stage card showing on a small screen; -1 picks */
};

static GamePlanState s_gp;

/* The Settings switch. Kept across rounds, saved by gamefront.c. */
static bool s_gpEnabled = true;

/* The bands file, read the first time a plan is drawn. */
static GamePlanBands s_gpBands;
static bool          s_gpBandsTried = false;

extern "C" bool lobbyGamePlanEnabled(void) {
    return s_gpEnabled;
}

extern "C" void lobbyGamePlanSetEnabled(bool on) {
    s_gpEnabled = on;
}

static void gamePlanWork(void) {
    GamePlanOptions opt = {};
    opt.viewerName = s_gp.viewer;
    gamePlanFromWbv(s_gp.bytes, s_gp.len, &opt, s_gp.plan);
    s_gp.status.store(GP_STATUS_READY, std::memory_order_release);
}

void lobbyGamePlanReset(void) {
#ifndef __EMSCRIPTEN__
    if (s_gp.worker.joinable()) s_gp.worker.join();
#endif
    free(s_gp.bytes);
    free(s_gp.plan);
    s_gp.bytes = nullptr;
    s_gp.plan = nullptr;
    s_gp.len = 0;
    s_gp.viewer[0] = '\0';
    /* open stays as it is: a popup that is up closes itself the next time it
       is drawn, on finding no plan. */
    s_gp.wantOpen = false;
    s_gp.status.store(GP_STATUS_NONE, std::memory_order_release);
}

void lobbyGamePlanFeed(const void *wbv, size_t len, const char *viewerName) {
    lobbyGamePlanReset();
    if (!s_gpEnabled || wbv == nullptr || len == 0 || viewerName == nullptr ||
        viewerName[0] == '\0') {
        return;
    }
    s_gp.bytes = (uint8_t *)malloc(len);
    s_gp.plan = (GamePlan *)calloc(1, sizeof(GamePlan));
    if (s_gp.bytes == nullptr || s_gp.plan == nullptr) {
        lobbyGamePlanReset();
        return;
    }
    memcpy(s_gp.bytes, wbv, len);
    s_gp.len = len;
    SDL_strlcpy(s_gp.viewer, viewerName, sizeof(s_gp.viewer));
    s_gp.status.store(GP_STATUS_WORKING, std::memory_order_release);
#ifndef __EMSCRIPTEN__
    s_gp.worker = std::thread(gamePlanWork);
#else
    gamePlanWork();
#endif
}

/* The plan, once the worker has one for this round. */
static const GamePlan *gamePlanReady(void) {
    if (!s_gpEnabled) return nullptr;
    if (s_gp.status.load(std::memory_order_acquire) != GP_STATUS_READY) return nullptr;
    if (s_gp.plan == nullptr || s_gp.plan->fail != GP_OK) return nullptr;
    return s_gp.plan;
}

static void gamePlanLoadBands(void) {
    if (s_gpBandsTried) return;
    s_gpBandsTried = true;
    size_t len = 0;
    void *text = SDL_LoadFile(GAMEPLAN_BANDS_PATH, &len);
    if (text != nullptr) {
        gamePlanBandsParse((const char *)text, len, &s_gpBands);
        SDL_free(text);
    }
}

/* ── small pieces ───────────────────────────────────────────────── */

/* m:ss of round time, into one of a few buffers so a sentence can hold two. */
static const char *gpClock(uint32_t ms) {
    static char buf[4][16];
    static int  next = 0;
    char *out = buf[next];
    next = (next + 1) % 4;
    unsigned secs = (unsigned)(ms / 1000u);
    snprintf(out, sizeof(buf[0]), "%u:%02u", secs / 60u, secs % 60u);
    return out;
}

static void gpWrapped(const char *text) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

static void gpWrappedColored(ImU32 col, const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    gpWrapped(text);
    ImGui::PopStyleColor();
}

static void gpSay(langid id) {
    gpWrapped(langGetText(id));
}

static void gpSayNum(langid id, int a, int b = 0, int c = 0, int d = 0) {
    MessageArgs args = {};
    args.number = a;
    args.number2 = b;
    args.number3 = c;
    args.number4 = d;
    gpWrapped(langGetTextFmt(id, &args));
}

static void gpSayAt(langid id, uint32_t ms, int a = 0, int b = 0, uint32_t ms2 = GP_NONE_MS) {
    MessageArgs args = {};
    SDL_strlcpy(args.string1, gpClock(ms), sizeof(args.string1));
    if (ms2 != GP_NONE_MS) SDL_strlcpy(args.string2, gpClock(ms2), sizeof(args.string2));
    args.number = a;
    args.number2 = b;
    gpWrapped(langGetTextFmt(id, &args));
}

static void gpPushSmall(void) {
    ImGui::PushFont(NULL, ImGui::GetStyle().FontSizeBase * GP_FONT_SMALL);
}

/* A word on a coloured tab, in the small print, on the line's text middle:
 * the FIX before a fix's heading and the Try: before its tip. */
static void gpChip(const char *text, ImU32 fill, ImU32 ink) {
    const float lineH = ImGui::GetTextLineHeight();
    gpPushSmall();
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
    dl->AddText(NULL, ImGui::GetStyle().FontSizeBase * GP_FONT_SMALL, ImVec2(p.x + padX, top + 1.0f), ink, text);
    ImGui::Dummy(ImVec2(sz.x + padX * 2.0f, lineH));
    ImGui::SameLine();
}

/* A tick, drawn: the UI font has no glyph for one. Sized to a line. */
static void gpTick(ImU32 col) {
    const float h = ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 pts[3] = { ImVec2(p.x + h * 0.15f, p.y + h * 0.52f), ImVec2(p.x + h * 0.40f, p.y + h * 0.78f),
                            ImVec2(p.x + h * 0.85f, p.y + h * 0.22f) };
    dl->AddPolyline(pts, 3, col, ImDrawFlags_None, SDL_max(2.0f, h * 0.12f));
}

/* Squares across the reel's shorter side when the reel shows a place: close
 * enough that the place fills the picture, with room for the pillboxes and
 * tanks round it. A pill line wider than that is shown whole, with this many
 * squares to spare. */
static const int GP_PLACE_SQUARES = 14;
static const int GP_PLACE_SPARE   = 4;
/* A pillbox's reach in squares when the plan does not say. */
static const int GP_CLOSED_REACH  = 8;

/* The reel zoomed in on a place: (x, y) in its middle, span squares of it
 * (0 for one spot) and what is round it in the picture. Nowhere shows the
 * whole map. */
static void gpShowPlace(int x, int y, int span) {
    if (x <= 0 || y <= 0) {
        lvEmbedShowWholeMap();
        return;
    }
    int squares = span + GP_PLACE_SPARE;
    if (squares < GP_PLACE_SQUARES) squares = GP_PLACE_SQUARES;
    lvEmbedShowPlace(x, y, squares);
}

/* A "Watch" button: the reel goes to that moment, zoomed in on the place. */
static void gpWatch(const char *id, uint32_t ms, int x, int y, int span = 0) {
    if (!lvEmbedIsActive()) return;
    ImGui::PushID(id);
    if (ImGui::Button(langGetText(STR_GAMEPLAN_WATCH))) {
        lvEmbedSeekToTime(ms);
        gpShowPlace(x, y, span);
    }
    ImGui::PopID();
}

/* A stage's name on its colour, and the time it ran. */
static void gpStageTitle(langid name, ImU32 col, uint32_t fromMs, uint32_t toMs) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    const char *text = langGetText(name);
    ImVec2 sz = ImGui::CalcTextSize(text);
    float padX = ImGui::GetStyle().FramePadding.x;
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + padX * 2, p.y + sz.y + 2.0f), col, 3.0f);
    dl->AddText(ImVec2(p.x + padX, p.y + 1.0f), IM_COL32(255, 255, 255, 255), text);
    ImGui::Dummy(ImVec2(sz.x + padX * 2, sz.y + 2.0f));
    if (toMs > fromMs) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s - %s", gpClock(fromMs), gpClock(toMs));
    }
}

/* When the bases-closed-off stage starts: the first side closed off, never
 * before the opening ends. */
static uint32_t gpClosedStart(const GamePlan *g) {
    uint32_t c = g->closedMs[0] < g->closedMs[1] ? g->closedMs[0] : g->closedMs[1];
    if (c == GP_NONE_MS) return g->durMs;
    return c < g->openEndMs ? g->openEndMs : c;
}

/* ── the stage band and chart ───────────────────────────────────── */

/* Height of the chart's plot under the stage band. */
static float gpChartPlotH(float s, bool compact) {
    return (compact ? 48.0f : 72.0f) * s;
}

static const langid kGpLegend[4] = { STR_GAMEPLAN_LEGEND_YOURS, STR_GAMEPLAN_LEGEND_THEIRS,
                                     STR_GAMEPLAN_LEGEND_BROKEN, STR_GAMEPLAN_LEGEND_SPIKE };

/* Width of one key item in the small print: its mark, a gap and its name. */
static float gpLegendItemW(int i) {
    gpPushSmall();
    const float lh = ImGui::GetTextLineHeight();
    const float w = lh + 3.0f + ImGui::CalcTextSize(langGetText(kGpLegend[i])).x;
    ImGui::PopFont();
    return w;
}

/* Lines the chart's key takes in a column this wide. */
static int gpLegendLines(float width) {
    const float gap = ImGui::GetStyle().ItemSpacing.x * 1.5f;
    int lines = 1;
    float x = 0.0f;
    for (int i = 0; i < 4; i++) {
        float need = gpLegendItemW(i);
        if (i > 0 && x + gap + need > width) {
            lines++;
            x = need;
        } else {
            x += (i > 0 ? gap : 0.0f) + need;
        }
    }
    return lines;
}

/* The key: one row of small items, wrapping only where the column is too
 * narrow for them. */
static void gpChartKey(void) {
    const struct { ImU32 col; int mark; } key[4] = {
        { GP_COL_YOURS, 0 }, { GP_COL_THEIRS, 0 }, { IM_COL32(220, 220, 220, 255), 1 }, { GP_COL_YOURS, 2 },
    };
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float gap = ImGui::GetStyle().ItemSpacing.x * 1.5f;
    gpPushSmall();
    const float lh = ImGui::GetTextLineHeight();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, ImGui::GetStyle().ItemSpacing.y));
    for (int i = 0; i < 4; i++) {
        const char *name = langGetText(kGpLegend[i]);
        float need = lh + 3.0f + ImGui::CalcTextSize(name).x;
        if (i > 0) {
            ImGui::SameLine(0.0f, gap);
            if (ImGui::GetContentRegionAvail().x < need) ImGui::NewLine();
        }
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 c(p.x + lh * 0.5f, p.y + lh * 0.5f);
        const float r = lh * 0.3f;
        if (key[i].mark == 0) {
            dl->AddLine(ImVec2(p.x + 1, c.y), ImVec2(p.x + lh - 1, c.y), key[i].col, 2.0f);
        } else if (key[i].mark == 1) {
            dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), key[i].col, 2.0f);
            dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), key[i].col, 2.0f);
        } else {
            dl->AddTriangleFilled(ImVec2(c.x, c.y - r), ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y + r),
                                  key[i].col);
        }
        ImGui::Dummy(ImVec2(lh, lh));
        ImGui::SameLine();
        ImGui::TextDisabled("%s", name);
    }
    ImGui::PopStyleVar();
    ImGui::PopFont();
}

static void gpChart(const GamePlan *g, float s, bool compact) {
    const float w = ImGui::GetContentRegionAvail().x;
    const float bandH = ImGui::GetTextLineHeight() + 4.0f;
    const float chartH = gpChartPlotH(s, compact);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, bandH + chartH + 4.0f));
    if (w < 40.0f || g->durMs == 0 || g->nSamples < 2) return;

    /* Clicking the chart moves the reel to that time. */
    if (ImGui::IsItemHovered() && lvEmbedIsActive()) {
        float ratio = (ImGui::GetIO().MousePos.x - p0.x) / w;
        if (ratio < 0.0f) ratio = 0.0f;
        if (ratio > 1.0f) ratio = 1.0f;
        ImGui::SetTooltip("%s", gpClock((uint32_t)(ratio * (float)g->durMs)));
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            lvEmbedSeekToTime((uint32_t)(ratio * (float)g->durMs));
        }
    }

    auto xAt = [&](uint32_t ms) { return p0.x + w * (float)ms / (float)g->durMs; };

    /* The stages. */
    const uint32_t closed = gpClosedStart(g);
    const struct { uint32_t from, to; ImU32 col; langid name; } stage[3] = {
        { 0, g->openEndMs, GP_COL_OPEN, STR_GAMEPLAN_STAGE_OPENING },
        { g->openEndMs, closed, GP_COL_WAR, STR_GAMEPLAN_STAGE_WAR },
        { closed, g->durMs, GP_COL_CLOSED, STR_GAMEPLAN_STAGE_CLOSED },
    };
    for (int i = 0; i < 3; i++) {
        if (stage[i].to <= stage[i].from) continue;
        float x0 = xAt(stage[i].from), x1 = xAt(stage[i].to);
        dl->AddRectFilled(ImVec2(x0, p0.y), ImVec2(x1 - 1.0f, p0.y + bandH), stage[i].col, 2.0f);
        const char *name = langGetText(stage[i].name);
        if (ImGui::CalcTextSize(name).x + 6.0f < x1 - x0) {
            dl->AddText(ImVec2(x0 + 3.0f, p0.y + 2.0f), IM_COL32(255, 255, 255, 255), name);
        }
    }

    /* Each side's pillboxes on the map over the round. */
    const float top = p0.y + bandH + 4.0f, bottom = top + chartH;
    dl->AddRectFilled(ImVec2(p0.x, top), ImVec2(p0.x + w, bottom), IM_COL32(0, 0, 0, 70), 2.0f);
    int most = 1;
    for (int k = 0; k < g->nSamples; k++) {
        if (g->pills[0][k] > most) most = g->pills[0][k];
        if (g->pills[1][k] > most) most = g->pills[1][k];
    }
    auto yAt = [&](int pills) {
        return bottom - 3.0f - (chartH - 8.0f) * (float)pills / (float)most;
    };
    /* A step a pixel or so apart at most: the panel is narrower than the
       round has samples in a long game. */
    int step = (int)((float)g->nSamples / w) + 1;
    for (int side = 1; side >= 0; side--) {
        ImU32 col = side == 0 ? GP_COL_YOURS : GP_COL_THEIRS;
        ImVec2 prev(xAt(0), yAt(g->pills[side][0]));
        for (int k = step; k < g->nSamples; k += step) {
            ImVec2 cur(xAt((uint32_t)k * GP_SAMPLE_MS), yAt(g->pills[side][k]));
            dl->AddLine(prev, ImVec2(cur.x, prev.y), col, 2.0f);
            dl->AddLine(ImVec2(cur.x, prev.y), cur, col, 2.0f);
            prev = cur;
        }
    }
    /* Pill lines broken, and your spikes. */
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < g->nLineEvents[side]; i++) {
            const GamePlanLineEvent *e = &g->lineEvents[side][i];
            if (e->kind != GP_LINE_BROKEN) continue;
            float x = xAt(e->ms);
            ImU32 col = side == 0 ? GP_COL_YOURS : GP_COL_THEIRS;
            dl->AddLine(ImVec2(x, top), ImVec2(x, bottom), col, 1.0f);
            dl->AddLine(ImVec2(x - 4, top + 2), ImVec2(x + 4, top + 10), col, 2.0f);
            dl->AddLine(ImVec2(x - 4, top + 10), ImVec2(x + 4, top + 2), col, 2.0f);
        }
    }
    for (int i = 0; i < g->nSpikes[0]; i++) {
        float x = xAt(g->spikes[0][i].ms);
        dl->AddTriangleFilled(ImVec2(x, bottom - 9), ImVec2(x - 4, bottom - 1), ImVec2(x + 4, bottom - 1),
                              GP_COL_YOURS);
    }
    gpChartKey();
}

/* ── The round ──────────────────────────────────────────────────── */

/* "You won" or "You lost", large, in green or red. */
static void gpHeadline(const GamePlan *g) {
    const langid id = g->winner == 0 ? STR_GAMEPLAN_H_WON : g->winner == 1 ? STR_GAMEPLAN_H_LOST
                                                                          : STR_GAMEPLAN_H_NONE;
    const ImU32 col = g->winner == 0 ? GP_COL_GOOD : g->winner == 1 ? GP_COL_LOST
                                                                    : ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PushFont(NULL, ImGui::GetStyle().FontSizeBase * GP_FONT_BIG);
    gpWrappedColored(col, langGetText(id));
    ImGui::PopFont();
}

static void gpCardOpening(const GamePlan *g) {
    gpStageTitle(STR_GAMEPLAN_STAGE_OPENING, GP_COL_OPEN, 0, g->openEndMs);
    if (g->openEndMs >= g->durMs) {
        gpSay(STR_GAMEPLAN_OPEN_NONE);
        return;
    }
    gpSayNum(STR_GAMEPLAN_OPEN_BODY, g->basesAtOpen[0], g->pillsAtOpen[0], g->basesAtOpen[1],
             g->pillsAtOpen[1]);
    gpWatch("open", g->openEndMs > 5000u ? g->openEndMs - 5000u : 0, g->openX, g->openY);
}

static void gpCardWar(const GamePlan *g) {
    gpStageTitle(STR_GAMEPLAN_STAGE_WAR, GP_COL_WAR, g->openEndMs, gpClosedStart(g));
    const bool mine = g->lineFormedMs[0] != GP_NONE_MS, theirs = g->lineFormedMs[1] != GP_NONE_MS;
    if (mine && theirs) {
        gpSayAt(STR_GAMEPLAN_WAR_LINES_BOTH, g->lineFormedMs[0], 0, 0, g->lineFormedMs[1]);
    } else if (mine) {
        gpSayAt(STR_GAMEPLAN_WAR_LINE_YOURS, g->lineFormedMs[0]);
    } else if (theirs) {
        gpSayAt(STR_GAMEPLAN_WAR_LINE_THEIRS, g->lineFormedMs[1]);
    } else {
        gpSay(STR_GAMEPLAN_WAR_NO_LINES);
    }
    if (g->lineBrokenMs[0] != GP_NONE_MS) gpSayAt(STR_GAMEPLAN_WAR_YOURS_BROKEN, g->lineBrokenMs[0]);
    if (g->lineBrokenMs[1] != GP_NONE_MS) gpSayAt(STR_GAMEPLAN_WAR_THEIRS_BROKEN, g->lineBrokenMs[1]);
    if ((mine || theirs) && g->lineBrokenMs[0] == GP_NONE_MS && g->lineBrokenMs[1] == GP_NONE_MS) {
        gpSay(STR_GAMEPLAN_WAR_NOT_BROKEN);
    }
    if (g->stealShare[0].den > 0) {
        gpSayNum(STR_GAMEPLAN_WAR_STEALS, g->stealShare[0].num, g->stealShare[1].num);
    }

    /* Watch the first break, from a minute before; else where a line formed. */
    const GamePlanLineEvent *seen = nullptr;
    for (int side = 0; side < 2 && seen == nullptr; side++) {
        for (int i = 0; i < g->nLineEvents[side]; i++) {
            if (g->lineEvents[side][i].kind == GP_LINE_BROKEN) {
                seen = &g->lineEvents[side][i];
                break;
            }
        }
    }
    if (seen != nullptr) {
        gpWatch("war", seen->ms > 60000u ? seen->ms - 60000u : 0, seen->x, seen->y, seen->span);
    } else if (mine || theirs) {
        const GamePlanLineEvent *e = &g->lineEvents[mine ? 0 : 1][0];
        gpWatch("war", e->ms, e->x, e->y, e->span);
    }
}

static void gpCardClosed(const GamePlan *g) {
    gpStageTitle(STR_GAMEPLAN_STAGE_CLOSED, GP_COL_CLOSED, gpClosedStart(g), g->durMs);
    if (g->closedMs[0] == GP_NONE_MS && g->closedMs[1] == GP_NONE_MS) {
        gpSay(STR_GAMEPLAN_CLOSED_NONE);
        return;
    }
    if (g->closedMs[0] != GP_NONE_MS) {
        gpSayAt(STR_GAMEPLAN_CLOSED_YOU, g->closedMs[0], g->basesAtClosed[0], g->safeAtClosed[0]);
        gpWatch("closed0", g->closedMs[0], g->closedX[0], g->closedY[0]);
    }
    if (g->closedMs[1] != GP_NONE_MS) {
        gpSayAt(STR_GAMEPLAN_CLOSED_THEM, g->closedMs[1], g->basesAtClosed[1], g->safeAtClosed[1]);
        gpWatch("closed1", g->closedMs[1], g->closedX[1], g->closedY[1]);
    }
}

static void gpSpikes(const GamePlan *g) {
    if (g->nSpikes[0] == 0) {
        gpSay(STR_GAMEPLAN_SPIKES_NONE);
        return;
    }
    const bool watch = lvEmbedIsActive();
    if (ImGui::BeginTable("##gpSpikes", watch ? 5 : 4,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_SPIKES_COL_TIME), ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_SPIKES_COL_WHERE));
        ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_SPIKES_COL_SUPPORT));
        ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_SPIKES_COL_RESULT));
        if (watch) ImGui::TableSetupColumn("##watch", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (int i = 0; i < g->nSpikes[0]; i++) {
            const GamePlanSpike *sp = &g->spikes[0][i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(gpClock(sp->ms));
            ImGui::TableNextColumn();
            gpSay(sp->beside ? STR_GAMEPLAN_SPIKE_BESIDE : STR_GAMEPLAN_SPIKE_NEAR);
            ImGui::TableNextColumn();
            gpSay(sp->alone ? STR_GAMEPLAN_SPIKE_ALONE : STR_GAMEPLAN_SPIKE_WITH);
            ImGui::TableNextColumn();
            if (sp->taker == GP_TAKER_STANDING) {
                gpSay(STR_GAMEPLAN_SPIKE_STOOD);
            } else {
                gpSayAt(sp->taker == GP_TAKER_ENEMY ? STR_GAMEPLAN_SPIKE_TAKEN
                        : sp->taker == GP_TAKER_OWN ? STR_GAMEPLAN_SPIKE_BACK
                                                    : STR_GAMEPLAN_SPIKE_DEAD,
                        sp->lifeMs);
            }
            if (watch) {
                ImGui::TableNextColumn();
                char id[16];
                snprintf(id, sizeof(id), "spike%d", i);
                gpWatch(id, sp->ms > 3000u ? sp->ms - 3000u : 0, sp->x, sp->y);
            }
        }
        ImGui::EndTable();
    }
}

static void gpTeam(const GamePlan *g) {
    ImGui::SeparatorText(langGetText(STR_GAMEPLAN_TEAM_TITLE));
    /* The number columns as wide as their headings, the names what is left. */
    if (!ImGui::BeginTable("##gpTeam", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        return;
    }
    ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_TEAM_COL_PLAYER), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_TEAM_COL_TAKEN));
    ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_TEAM_COL_PLACED));
    ImGui::TableSetupColumn(langGetText(STR_GAMEPLAN_TEAM_COL_TANKS));
    ImGui::TableHeadersRow();
    for (int i = 0; i < GP_SLOTS; i++) {
        const GamePlanPlayer *pl = &g->players[i];
        if (!pl->present || pl->side != 0) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (pl->isBot) ImGui::TextColored(wbThemeColor(g_theme->botBadge), "%s", pl->name);
        else ImGui::TextUnformatted(pl->name);
        ImGui::TableNextColumn();
        ImGui::Text("%d", (int)pl->pillsTaken);
        ImGui::TableNextColumn();
        ImGui::Text("%d", (int)pl->pillsPlaced);
        ImGui::TableNextColumn();
        ImGui::Text("%d", (int)pl->tanksLost);
    }
    ImGui::EndTable();
}

/* A button that reads as pressed while what it names is the one showing. */
static bool gpViewButton(const char *label, bool current) {
    if (current) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    bool hit = ImGui::Button(label);
    if (current) ImGui::PopStyleColor();
    return hit;
}

/* The stage most worth a look, for a screen that shows one card. */
static int gpHeadlineStage(const GamePlan *g) {
    if (g->lineBrokenMs[0] != GP_NONE_MS || g->lineBrokenMs[1] != GP_NONE_MS) return 1;
    if (g->closedMs[0] != GP_NONE_MS || g->closedMs[1] != GP_NONE_MS) return 2;
    return 0;
}

/* The headline and a card for each stage, then the team's table. A small
 * screen has room for one card: a button for each stage picks it, and the
 * table is with the spikes. */
static void gpViewRound(const GamePlan *g, bool compact) {
    gpHeadline(g);
    ImGui::Spacing();
    if (!compact) {
        gpCardOpening(g);
        ImGui::Spacing();
        gpCardWar(g);
        ImGui::Spacing();
        gpCardClosed(g);
        gpTeam(g);
        return;
    }
    if (s_gp.stage < 0 || s_gp.stage > 2) s_gp.stage = gpHeadlineStage(g);
    static const langid names[3] = { STR_GAMEPLAN_STAGE_OPENING, STR_GAMEPLAN_STAGE_WAR,
                                     STR_GAMEPLAN_STAGE_CLOSED };
    for (int i = 0; i < 3; i++) {
        if (i > 0) ImGui::SameLine();
        if (gpViewButton(langGetText(names[i]), s_gp.stage == i)) s_gp.stage = i;
    }
    ImGui::Spacing();
    if (s_gp.stage == 0) gpCardOpening(g);
    else if (s_gp.stage == 1) gpCardWar(g);
    else gpCardClosed(g);
}

/* ── How each stage went ────────────────────────────────────────── */

/* Set while the rows are drawn on a small screen, where the gap above each
 * row is what would put the last one below the fold. */
static bool s_gpTightRows = false;

/* A small arrow pointing right, a line high: "this way is better". */
static void gpBetterArrow(ImU32 col) {
    const float h = ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float y = p.y + h * 0.5f;
    dl->AddLine(ImVec2(p.x + 1.0f, y), ImVec2(p.x + h * 0.9f, y), col, 2.0f);
    dl->AddTriangleFilled(ImVec2(p.x + h, y), ImVec2(p.x + h * 0.6f, y - h * 0.25f),
                          ImVec2(p.x + h * 0.6f, y + h * 0.25f), col);
    ImGui::Dummy(ImVec2(h, h));
}

/* The key over the rows: the winners' shading, and which way is better. */
static void gpStagesKey(bool bands) {
    gpPushSmall();
    const float h = ImGui::GetTextLineHeight();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (bands) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(ImVec2(p.x, p.y + h * 0.15f), ImVec2(p.x + h * 0.9f, p.y + h * 0.85f),
                          IM_COL32(96, 200, 112, 90), 2.0f);
        dl->AddLine(ImVec2(p.x + h * 0.45f, p.y + h * 0.15f), ImVec2(p.x + h * 0.45f, p.y + h * 0.85f),
                    IM_COL32(96, 200, 112, 220), 2.0f);
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::TextDisabled("%s", langGetText(STR_GAMEPLAN_STAGES_LEGEND));
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 3.0f);
    }
    gpBetterArrow(ImGui::GetColorU32(ImGuiCol_TextDisabled));
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::TextDisabled("%s", langGetText(STR_GAMEPLAN_STAGES_BETTER));
    ImGui::PopFont();
}

/* One row: what it measures, then your side's count and a bar from none to
 * all with your side marked and, when there is one, the winning sides'
 * range. Every bar runs from worse on the left to better on the right, so a
 * row where less is better is drawn the other way round. asShare shows a
 * share of the round's time, whose count is of samples and means nothing to
 * a player. */
static void gpRow(langid label, const GamePlanShare *v, const GamePlanBand *band, bool higherIsBetter,
                  bool asShare = false) {
    if (!s_gpTightRows) ImGui::Spacing();
    gpSay(label);
    if (v->den == 0) {
        ImGui::TextDisabled("%s", langGetText(STR_GAMEPLAN_ROW_NONE));
        return;
    }
    const int pct = (int)(100u * v->num / v->den);
    /* The counts in a column of their own, so the bars all start together. */
    MessageArgs wide = {};
    wide.number = 888;
    wide.number2 = 888;
    const float valueW = ImGui::CalcTextSize(langGetTextFmt(STR_GAMEPLAN_ROW_OF, &wide)).x;
    char value[64];
    if (asShare) {
        snprintf(value, sizeof(value), "%d%%", pct);
    } else {
        MessageArgs args = {};
        args.number = v->num;
        args.number2 = v->den;
        SDL_strlcpy(value, langGetTextFmt(STR_GAMEPLAN_ROW_OF, &args), sizeof(value));
    }
    ImGui::TextUnformatted(value);
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::Dummy(ImVec2(SDL_max(0.0f, valueW - ImGui::CalcTextSize(value).x), ImGui::GetTextLineHeight()));
    ImGui::SameLine();

    auto across = [&](int p) { return higherIsBetter ? p : 100 - p; };
    const float w = ImGui::GetContentRegionAvail().x;
    const float lineH = ImGui::GetTextLineHeight();
    const float h = lineH * 0.7f;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    p.y += (lineH - h) * 0.5f;
    ImGui::Dummy(ImVec2(w, lineH));
    if (w < 20.0f) return;
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(0, 0, 0, 80), 3.0f);
    ImU32 mark = ImGui::GetColorU32(ImGuiCol_Text);
    if (band != nullptr && band->have) {
        int lo = across(band->lowPct), hi = across(band->highPct);
        if (lo > hi) { int t = lo; lo = hi; hi = t; }
        float x0 = p.x + w * lo / 100.0f, x1 = p.x + w * hi / 100.0f;
        float xm = p.x + w * across(band->midPct) / 100.0f;
        if (x1 < x0 + 3.0f) x1 = x0 + 3.0f;
        dl->AddRectFilled(ImVec2(x0, p.y), ImVec2(x1, p.y + h), IM_COL32(96, 200, 112, 90), 3.0f);
        dl->AddLine(ImVec2(xm, p.y), ImVec2(xm, p.y + h), IM_COL32(96, 200, 112, 220), 2.0f);
        const int at = across(pct);
        mark = at >= lo ? GP_COL_GOOD : GP_COL_BAD;
    }
    float x = p.x + w * (float)across(pct) / 100.0f;
    dl->AddCircleFilled(ImVec2(x, p.y + h * 0.5f), h * 0.5f + 1.0f, IM_COL32(20, 20, 20, 255));
    dl->AddCircleFilled(ImVec2(x, p.y + h * 0.5f), h * 0.5f - 1.0f, mark);
}

/* The rows, stage by stage. A small screen gives them the popup's whole
 * width in two columns; there is no Watch button here to need the reel. */
static void gpViewStages(const GamePlan *g, bool compact) {
    gamePlanLoadBands();
    const int shape = g->equalSides;
    /* Sides of one, two or three, and only a size the file has games for. */
    const bool bands = shape >= 1 && shape <= 3 && s_gpBands.loaded && s_gpBands.games[shape] > 0;
    auto band = [&](GamePlanBandRow row) -> const GamePlanBand * {
        return bands ? &s_gpBands.band[shape][row] : nullptr;
    };
    auto war = [&]() {
        gpStageTitle(STR_GAMEPLAN_STAGE_WAR, GP_COL_WAR, 0, 0);
        gpRow(STR_GAMEPLAN_ROW_STEAL, &g->stealShare[0], band(GP_BAND_STEAL_SHARE), true);
        gpRow(STR_GAMEPLAN_ROW_DEAD, &g->deadLost[0], band(GP_BAND_DEAD_LOST), false);
        gpRow(STR_GAMEPLAN_ROW_LONE, &g->lonePlaced[0], nullptr, false);
    };
    auto closed = [&]() {
        gpStageTitle(STR_GAMEPLAN_STAGE_CLOSED, GP_COL_CLOSED, 0, 0);
        gpRow(STR_GAMEPLAN_ROW_FEWSAFE, &g->fewSafe[0], band(GP_BAND_FEW_SAFE), false, true);
    };

    gpStagesKey(bands);
    ImGui::Spacing();
    if (!compact) {
        war();
        ImGui::Spacing();
        closed();
        return;
    }
    if (!ImGui::BeginTable("##gpStageCols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextRow();
    s_gpTightRows = true;
    ImGui::TableNextColumn();
    war();
    ImGui::TableNextColumn();
    closed();
    s_gpTightRows = false;
    ImGui::EndTable();
}

/* ── the coach ──────────────────────────────────────────────────── */

/* One page: a thing to fix, or what went well. */
struct GpCoachPage {
    bool                     well;
    const GamePlanCoachItem *fix;       /* the fix, on a fix page */
};

/* The pages in the order they are read. A side that did not win reads what
 * to fix, biggest first, and ends on what went well; a side that won starts
 * with what went well and ends on its one thing to work on. */
static int gpCoachPages(const GamePlan *g, const GamePlanCoach *c, GpCoachPage out[GP_COACH_FIX_MAX + 1]) {
    int n = 0;
    const bool won = g->winner == 0;
    if (won && c->nWell > 0) out[n++] = { true, nullptr };
    for (int i = 0; i < c->nFix; i++) out[n++] = { false, &c->fix[i] };
    if (!won && c->nWell > 0) out[n++] = { true, nullptr };
    return n;
}

/* The page showing, with the page number kept in range; NULL when the
 * coach has no pages. *count is how many there are. */
static const GpCoachPage *gpCoachCurrent(const GamePlan *g, int *count) {
    static GpCoachPage pages[GP_COACH_FIX_MAX + 1];
    const int n = gpCoachPages(g, &s_gp.coach, pages);
    if (count != nullptr) *count = n;
    if (n == 0) return nullptr;
    if (s_gp.page < 0) s_gp.page = 0;
    if (s_gp.page >= n) s_gp.page = n - 1;
    return &pages[s_gp.page];
}

/* The first thing that went well with a moment of its own, or -1. */
static int gpFirstWellMoment(const GamePlanCoach *c) {
    for (int i = 0; i < c->nWell; i++) {
        if (c->well[i].ms != GP_NONE_MS) return i;
    }
    return -1;
}

/* Where the reel is for a page: the fix's moment, or the line of what went
 * well picked. NULL for a page with no moment. */
static const GamePlanCoachItem *gpCoachMoment(const GpCoachPage *pg) {
    if (pg == nullptr) return nullptr;
    if (!pg->well) return pg->fix;
    if (s_gp.well >= 0 && s_gp.well < s_gp.coach.nWell && s_gp.coach.well[s_gp.well].ms != GP_NONE_MS) {
        return &s_gp.coach.well[s_gp.well];
    }
    return nullptr;
}

/* The reel zoomed in on where a coach page's moment happened, or out to the
 * whole map for a page with no place. */
static void gpCoachShowPlace(const GamePlanCoachItem *it) {
    if (!lvEmbedIsActive()) return;
    if (it == nullptr || it->ms == GP_NONE_MS) {
        lvEmbedShowWholeMap();
        return;
    }
    /* Bases closed off: far enough out to show the reach of the pillboxes
       over them, which the page's shading draws. */
    int span = it->span;
    const bool fix = it >= s_gp.coach.fix && it < s_gp.coach.fix + s_gp.coach.nFix;
    if (fix && it->kind == GP_FIX_CLOSED && span < 2 * GP_CLOSED_REACH) span = 2 * GP_CLOSED_REACH;
    gpShowPlace(it->x, it->y, span);
}

/* The reel at a coach page's moment, zoomed in on where it happened. */
static void gpCoachSeek(const GamePlanCoachItem *it) {
    if (!lvEmbedIsActive()) return;
    if (it != nullptr && it->ms != GP_NONE_MS) lvEmbedSeekToTime(it->ms);
    gpCoachShowPlace(it);
}

/* The heading, what happened and what to try for one fix; tip is 0 for a
 * fix with nothing to try. */
static void gpCoachFixText(const GamePlanCoachItem *it, langid *title, char *body, size_t bodySz, langid *tip) {
    MessageArgs args = {};
    langid b = 0;
    args.number = it->a;
    args.number2 = it->b;
    *tip = 0;
    switch (it->kind) {
        case GP_FIX_LINE_THIN:
            *title = STR_GAMEPLAN_COACH_THIN_T; b = STR_GAMEPLAN_COACH_THIN_B;
            break;
        case GP_FIX_LINE_TANKS:
            *title = STR_GAMEPLAN_COACH_TANKS_T;
            b = it->variant ? STR_GAMEPLAN_COACH_TANKS_B_NONE : STR_GAMEPLAN_COACH_TANKS_B_OUT;
            *tip = STR_GAMEPLAN_COACH_TANKS_TIP;
            break;
        case GP_FIX_LINE_BASES:
            *title = STR_GAMEPLAN_COACH_BASES_T;
            b = it->a == 0 ? STR_GAMEPLAN_COACH_BASES_B_NONE : STR_GAMEPLAN_COACH_BASES_B_ONE;
            *tip = STR_GAMEPLAN_COACH_BASES_TIP;
            break;
        case GP_FIX_NO_LINE:
            *title = STR_GAMEPLAN_COACH_NOLINE_T; b = STR_GAMEPLAN_COACH_NOLINE_B;
            *tip = STR_GAMEPLAN_COACH_NOLINE_TIP;
            break;
        case GP_FIX_DEAD_PILLS:
            *title = STR_GAMEPLAN_COACH_DEAD_T;
            b = it->a == it->b ? STR_GAMEPLAN_COACH_DEAD_B_ALL : STR_GAMEPLAN_COACH_DEAD_B;
            *tip = STR_GAMEPLAN_COACH_DEAD_TIP;
            break;
        case GP_FIX_CLOSED:
            *title = STR_GAMEPLAN_COACH_CLOSED_T; b = STR_GAMEPLAN_COACH_CLOSED_B;
            *tip = STR_GAMEPLAN_COACH_CLOSED_TIP;
            break;
        default:
            *title = STR_GAMEPLAN_COACH_OPEN_T; b = STR_GAMEPLAN_COACH_OPEN_B;
            break;
    }
    SDL_strlcpy(body, langGetTextFmt(b, &args), bodySz);
}

/* One thing that went well, as a short line. */
static const char *gpCoachWellText(const GamePlanCoachItem *it) {
    MessageArgs args = {};
    langid id;
    SDL_strlcpy(args.string2, gpClock(it->spanMs), sizeof(args.string2));
    args.number = it->a;
    args.number2 = it->b;
    switch (it->kind) {
        case GP_WELL_BROKE_LINE: id = STR_GAMEPLAN_COACH_W_BROKE; break;
        case GP_WELL_LINE_HELD:  id = STR_GAMEPLAN_COACH_W_HELD; break;
        case GP_WELL_KEPT_DEAD:  id = STR_GAMEPLAN_COACH_W_DEAD; break;
        case GP_WELL_CLOSED:     id = STR_GAMEPLAN_COACH_W_CLOSED; break;
        case GP_WELL_STEALS:     id = STR_GAMEPLAN_COACH_W_STEALS; break;
        case GP_WELL_OPENING:    id = STR_GAMEPLAN_COACH_W_OPEN; break;
        default:                 id = STR_GAMEPLAN_COACH_W_SPIKE; break;
    }
    return langGetTextFmt(id, &args);
}

/* ── marks over the reel ────────────────────────────────────────── */

/* Points round each ring: enough to look round when the reel is close in. */
static const int GP_RING_POINTS = 48;

/* A ring of `radius` squares round map point (cx, cy), in the picture: a
 * circle in 2D, the circle on the ground in 3D. fill 0 for none. False when
 * part of it could not be placed. */
static bool gpMarkRing(float cx, float cy, float radius, ImU32 line, float thick, ImU32 fill = 0) {
    ImVec2 pts[GP_RING_POINTS];
    for (int i = 0; i < GP_RING_POINTS; i++) {
        const float a = (float)i * 6.2831853f / (float)GP_RING_POINTS;
        if (!lobbyReelMapToScreen(cx + radius * cosf(a), cy + radius * sinf(a), &pts[i])) return false;
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (fill != 0) dl->AddConvexPolyFilled(pts, GP_RING_POINTS, fill);
    dl->AddPolyline(pts, GP_RING_POINTS, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, thick + 2.0f);
    dl->AddPolyline(pts, GP_RING_POINTS, line, ImDrawFlags_Closed, thick);
    return true;
}

/* A cross on a square, a little under a square wide. */
static void gpMarkCross(int x, int y, ImU32 col) {
    ImVec2 a, b, c, d;
    const float cx = (float)x + 0.5f, cy = (float)y + 0.5f, r = 0.45f;
    if (!lobbyReelMapToScreen(cx - r, cy - r, &a) || !lobbyReelMapToScreen(cx + r, cy + r, &b) ||
        !lobbyReelMapToScreen(cx - r, cy + r, &c) || !lobbyReelMapToScreen(cx + r, cy - r, &d)) {
        return;
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float t = SDL_max(3.0f, SDL_fabsf(b.x - a.x) * 0.18f);
    dl->AddLine(a, b, IM_COL32(0, 0, 0, 200), t + 2.0f);
    dl->AddLine(c, d, IM_COL32(0, 0, 0, 200), t + 2.0f);
    dl->AddLine(a, b, col, t);
    dl->AddLine(c, d, col, t);
}

/* A pin over a square: a dot on it and a drop above it, so it reads over the
 * base or the pillbox drawn there. */
static void gpMarkPin(int x, int y, ImU32 col) {
    ImVec2 at;
    if (!lobbyReelMapToScreen((float)x + 0.5f, (float)y + 0.5f, &at)) return;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float r = 9.0f;
    const ImVec2 head(at.x, at.y - r * 2.6f);
    dl->AddTriangleFilled(ImVec2(head.x - r * 0.8f, head.y + r * 0.5f), ImVec2(head.x + r * 0.8f, head.y + r * 0.5f),
                          at, IM_COL32(0, 0, 0, 200));
    dl->AddCircleFilled(head, r + 1.5f, IM_COL32(0, 0, 0, 200));
    dl->AddTriangleFilled(ImVec2(head.x - r * 0.7f, head.y + r * 0.55f), ImVec2(head.x + r * 0.7f, head.y + r * 0.55f),
                          ImVec2(at.x, at.y - 1.5f), col);
    dl->AddCircleFilled(head, r, col);
    dl->AddCircleFilled(head, r * 0.4f, IM_COL32(20, 20, 20, 255));
}

/* The marks for the coach page showing, over the reel's last picture: a
 * pulsing ring on the page's place, and what the page is about. They belong
 * to the page and go when it is turned. */
static void gpDrawMarks(const GamePlan *g, const GpCoachPage *pg) {
    ImVec2 lo, hi;
    if (pg == nullptr || !lobbyReelPictureRect(&lo, &hi)) return;
    const GamePlanCoachItem *it = gpCoachMoment(pg);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(lo, hi, true);

    if (!pg->well && it != nullptr) {
        const GamePlanWhy *y = &g->ownLine;
        switch (it->kind) {
            case GP_FIX_LINE_THIN:
                for (int i = 0; i < y->weakPills && i < GP_SLOTS; i++) {
                    gpMarkRing((float)y->weakX[i] + 0.5f, (float)y->weakY[i] + 0.5f, 1.1f, GP_COL_LOST, 3.0f);
                }
                break;
            case GP_FIX_DEAD_PILLS: {
                const int n = g->nDeadKept[0] > 0 ? g->nDeadKept[0] : 0;
                for (int i = 0; i < n; i++) gpMarkCross(g->deadKeptX[0][i], g->deadKeptY[0][i], GP_COL_LOST);
                if (n == 0 && g->deadLostX[0] > 0) gpMarkCross(g->deadLostX[0], g->deadLostY[0], GP_COL_LOST);
                break;
            }
            case GP_FIX_CLOSED: {
                const float range = (float)(g->pillRange > 0 ? g->pillRange : GP_CLOSED_REACH);
                for (int i = 0; i < g->nClosedPills[0]; i++) {
                    gpMarkRing((float)g->closedPillX[0][i] + 0.5f, (float)g->closedPillY[0][i] + 0.5f, range,
                               IM_COL32(232, 84, 72, 200), 2.0f, IM_COL32(232, 84, 72, 34));
                }
                break;
            }
            case GP_FIX_LINE_BASES:
                if (y->safeBasesNear > 0 && y->safeBaseX > 0) gpMarkPin(y->safeBaseX, y->safeBaseY, GP_COL_GOOD);
                else if (it->x > 0) gpMarkPin(it->x, it->y, GP_COL_BAD);
                break;
            default:
                break;
        }
    }

    /* The place itself, pulsing so the eye finds it. */
    if (it != nullptr && it->ms != GP_NONE_MS && it->x > 0) {
        const float t = (float)ImGui::GetTime();
        const float pulse = 0.5f + 0.5f * sinf(t * 4.0f);
        /* Round a spot, or the middle of a line: a ring round a whole long
           line would fill the picture and say nothing. */
        float r = it->span > 0 ? SDL_min((float)it->span * 0.5f + 1.5f, 4.0f) : 2.0f;
        r *= 1.0f + 0.12f * pulse;
        const int alpha = 150 + (int)(105.0f * pulse);
        gpMarkRing((float)it->x + 0.5f, (float)it->y + 0.5f, r, IM_COL32(255, 230, 90, alpha), 2.5f);
    }
    dl->PopClipRect();
}

/* The coach: one page at a time, each one thing with the replay at its
 * moment, and Back and Next under it. */
static void gpViewCoach(const GamePlan *g) {
    const GamePlanCoach *c = &s_gp.coach;
    int n = 0;
    const GpCoachPage *pg = gpCoachCurrent(g, &n);
    gpHeadline(g);
    ImGui::Spacing();
    if (pg == nullptr) {
        gpSay(STR_GAMEPLAN_COACH_NOTHING);
        return;
    }
    /* A page turned to shows its moment without being asked. */
    if (s_gp.seekedPage != s_gp.page && lvEmbedIsActive()) {
        s_gp.seekedPage = s_gp.page;
        s_gp.well = pg->well ? gpFirstWellMoment(c) : -1;
        gpCoachSeek(gpCoachMoment(pg));
    } else if (s_gp.reelResized) {
        /* The reel keeps its top left corner when it changes size, so the
           place goes back to the middle of it. */
        gpCoachShowPlace(gpCoachMoment(pg));
    }

    if (pg->well) {
        gpWrappedColored(GP_COL_GOOD, langGetText(STR_GAMEPLAN_COACH_LABEL_WELL));
        ImGui::Spacing();
        const float tickW = ImGui::GetTextLineHeight() + 4.0f;
        for (int i = 0; i < c->nWell; i++) {
            const GamePlanCoachItem *it = &c->well[i];
            ImGui::PushID(i);
            gpTick(GP_COL_GOOD);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + tickW);
            const char *text = gpCoachWellText(it);
            if (lvEmbedIsActive()) {
                /* A line with a moment of its own takes the reel there; one
                   with none, such as a count over the round, shows the whole
                   map. */
                if (ImGui::Selectable(text, s_gp.well == i, ImGuiSelectableFlags_None,
                                      ImVec2(ImGui::CalcTextSize(text).x, 0.0f))) {
                    s_gp.well = i;
                    gpCoachSeek(it);
                }
            } else {
                ImGui::TextUnformatted(text);
            }
            ImGui::PopID();
        }
    } else {
        langid title = 0, tip = 0;
        char body[400];
        gpCoachFixText(pg->fix, &title, body, sizeof(body), &tip);
        gpChip(langGetText(STR_GAMEPLAN_COACH_FIX), GP_COL_FIX, IM_COL32(255, 255, 255, 255));
        gpWrapped(langGetText(title));
        gpWrappedColored(ImGui::GetColorU32(ImGuiCol_TextDisabled), body);
        if (tip != 0) {
            ImGui::Spacing();
            gpChip(langGetText(STR_GAMEPLAN_COACH_TRY), 0, GP_COL_MID);
            gpWrappedColored(GP_COL_MID, langGetText(tip));
        }
    }

    /* Back, the page count, Next, and Replay for the moment again: along the
       bottom of the column, so they stay where they are from page to page. */
    {
        const float rowY = ImGui::GetWindowHeight() - ImGui::GetFrameHeightWithSpacing() -
                           ImGui::GetStyle().WindowPadding.y;
        if (ImGui::GetCursorPosY() < rowY) ImGui::SetCursorPosY(rowY);
    }
    ImGui::BeginDisabled(s_gp.page == 0);
    if (ImGui::Button(langGetText(STR_GAMEPLAN_COACH_BACK))) s_gp.page--;
    ImGui::EndDisabled();
    ImGui::SameLine();
    {
        MessageArgs args = {};
        args.number = s_gp.page + 1;
        args.number2 = n;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(langGetTextFmt(STR_GAMEPLAN_COACH_PAGE_OF, &args));
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(s_gp.page >= n - 1);
    if (ImGui::Button(langGetText(STR_GAMEPLAN_COACH_NEXT))) s_gp.page++;
    ImGui::EndDisabled();
    const GamePlanCoachItem *moment = gpCoachMoment(pg);
    if (moment != nullptr && moment->ms != GP_NONE_MS && lvEmbedIsActive()) {
        ImGui::SameLine();
        if (ImGui::Button(langGetText(STR_GAMEPLAN_COACH_REPLAY))) gpCoachSeek(moment);
    }
}

/* ── the popup ──────────────────────────────────────────────────── */

#define GAMEPLAN_POPUP_ID "###gameplan"

bool lobbyGamePlanPopupOpen(void) {
    return s_gp.open;
}

void lobbyGamePlanRenderButton(float s) {
    (void)s;
    if (gamePlanReady() == nullptr) return;
    if (ImGui::Button(langGetText(STR_GAMEPLAN_BTN_PLAN), ImVec2(-FLT_MIN, 0.0f))) {
        s_gp.wantOpen = true;
    }
    imguiHelpTooltip(langGetText(STR_GAMEPLAN_BTN_TIP));
}

/* The left column: the round's reel, which the popup has for as long as it is
 * up, with the coach page's marks over it, and under it the stage band and
 * chart, which a click also seeks. */
static void gpReelColumn(const GamePlan *g, float s, bool compact) {
    const ImGuiStyle &st = ImGui::GetStyle();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    gpPushSmall();
    const float keyH = ImGui::GetTextLineHeightWithSpacing() * (float)gpLegendLines(avail.x);
    ImGui::PopFont();
    /* What the transport row, the chart and its key need under the picture. */
    const float under = ImGui::GetFrameHeightWithSpacing() +
                        ImGui::GetTextLineHeight() + 4.0f + gpChartPlotH(s, compact) + 4.0f + st.ItemSpacing.y +
                        keyH + st.ItemSpacing.y + s_gp.underExtra;
    ImVec2 rect(avail.x, avail.y - under);
    if (rect.y > rect.x) rect.y = rect.x;
    if (rect.x < 1.0f) rect.x = 1.0f;
    if (rect.y < 1.0f) rect.y = 1.0f;
    s_gp.reelResized = rect.x != s_gp.reelRect.x || rect.y != s_gp.reelRect.y;
    s_gp.reelRect = rect;
    if (!lobbyReelRenderForGamePlan(rect)) {
        ImGui::Dummy(rect);
    } else if (!s_gp.numbers) {
        /* Drawn over the picture, then back to where the reel left off. */
        const ImVec2 after = ImGui::GetCursorScreenPos();
        gpDrawMarks(g, gpCoachCurrent(g, nullptr));
        ImGui::SetCursorScreenPos(after);
    }
    gpChart(g, s, compact);
    /* The transport row is taller on some screens (a Steam Deck's larger
       buttons) than the estimate above: what ran past the column's foot is
       taken off the picture from the next frame, so the chart's key shows. */
    const float over = ImGui::GetCursorPosY() + st.WindowPadding.y - ImGui::GetWindowHeight();
    if (over > 0.5f && s_gp.underExtra < 200.0f) s_gp.underExtra += over;
}

void lobbyGamePlanRenderModal(float s) {
    if (s_gp.wantOpen) {
        s_gp.wantOpen = false;
        if (gamePlanReady() != nullptr) {
            s_gp.open = true;
            s_gp.view = GP_VIEW_ROUND;
            s_gp.numbers = false;
            s_gp.page = 0;
            s_gp.seekedPage = -1;
            s_gp.well = -1;
            s_gp.reelRect = ImVec2(0.0f, 0.0f);
            s_gp.underExtra = 0.0f;
            gamePlanCoach(gamePlanReady(), &s_gp.coach);
            s_gp.stage = -1;
            ImGui::OpenPopup(GAMEPLAN_POPUP_ID);
        }
    }
    if (!s_gp.open) return;

    {
        /* Nearly the whole window, so the reel and a view fit side by side
           without scrolling on a 1280 x 800 screen; capped so the lines stay
           a readable length on a wide one. Sized and centred on every
           opening, as the lobby's other large dialogs are. */
        ImVec2 vp = ImGui::GetMainViewport()->Size;
        float w = SDL_min(vp.x * 0.96f, 1500.0f * s);
        float h = SDL_min(vp.y * 0.96f, 980.0f * s);
        ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Appearing);
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                                ImVec2(0.5f, 0.5f));
    }
    char title[160];
    SDL_snprintf(title, sizeof(title), "%s%s", langGetText(STR_GAMEPLAN_BTN_PLAN), GAMEPLAN_POPUP_ID);
    bool open = true;
    if (!ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar)) {
        /* Not begun means it is closed: the title bar's X, or an Escape or the
           controller's back button that reached the popup itself. */
        s_gp.open = false;
        return;
    }
    /* The round this was the plan of has gone: the lobby moved on. */
    const GamePlan *g = gamePlanReady();
    if (g == nullptr) {
        s_gp.open = false;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    /* Along the top: the coach has one button, to the numbers; the numbers
       have one back to the coach and one for each of their views. */
    if (!s_gp.numbers) {
        if (ImGui::Button(langGetText(STR_GAMEPLAN_COACH_BTN_NUMBERS))) s_gp.numbers = true;
    } else {
        if (ImGui::Button(langGetText(STR_GAMEPLAN_COACH_BTN_COACH))) {
            s_gp.numbers = false;
            /* Back on the coach, the reel goes back to the page's moment. */
            s_gp.seekedPage = -1;
        }
        const struct { int view; langid label; langid tip; } views[3] = {
            { GP_VIEW_ROUND, STR_GAMEPLAN_VIEW_ROUND, 0 },
            { GP_VIEW_SPIKES, STR_GAMEPLAN_SPIKES_TITLE, STR_GAMEPLAN_SPIKES_INTRO },
            { GP_VIEW_STAGES, STR_GAMEPLAN_VIEW_STAGES, 0 },
        };
        for (int i = 0; i < 3; i++) {
            ImGui::SameLine();
            if (gpViewButton(langGetText(views[i].label), s_gp.view == views[i].view)) {
                s_gp.view = views[i].view;
            }
            if (views[i].tip != 0) ImGui::SetItemTooltip("%s", langGetText(views[i].tip));
        }
    }
    ImGui::Separator();

    /* The reel on the left, the view on the right, the Close row under both.
       Both columns are flattened into the popup for the controller, so the
       stick moves from the view buttons into either one and back. */
    const float footerH = ImGui::GetStyle().ItemSpacing.y * 3.0f + 1.0f + ImGui::GetFrameHeightWithSpacing();
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float bodyH = room.y - footerH;
    /* A screen with room for fewer than this many lines, a Steam Deck's with
       its larger text, shows one stage card at a time so that nothing is
       below the fold, where a controller has no way to scroll text with no
       button in it. */
    const bool compact = bodyH < 24.0f * ImGui::GetTextLineHeightWithSpacing();
    const bool wide = compact && s_gp.numbers && s_gp.view == GP_VIEW_STAGES;
    if (!wide) {
        /* The coach needs a few lines beside the reel, so the reel has most
           of the width; the numbers need room for their tables. */
        float leftW = room.x * (s_gp.numbers ? 0.42f : 0.60f);
        if (s_gp.numbers && leftW > bodyH) leftW = bodyH;
        ImGui::BeginChild("##gpReel", ImVec2(leftW, bodyH), ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        gpReelColumn(g, s, compact);
        ImGui::EndChild();
        ImGui::SameLine();
    }
    ImGui::BeginChild("##gpView", ImVec2(0.0f, bodyH), ImGuiChildFlags_NavFlattened);
    if (!s_gp.numbers) {
        gpViewCoach(g);
    } else if (s_gp.view == GP_VIEW_SPIKES) {
        gpSpikes(g);
        if (compact) gpTeam(g);
    } else if (s_gp.view == GP_VIEW_STAGES) {
        gpViewStages(g, compact);
    } else {
        gpViewRound(g, compact);
    }
    ImGui::EndChild();

    if (WBUI::DialogFooter(/*cancelLabel*/ nullptr, /*confirmLabel*/ langGetText(STR_CLOSE)) !=
            WBUI::FOOTER_NONE ||
        !open) {
        s_gp.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

#else /* !BOLO_LOBBY_REEL */

static bool s_gpEnabled = true;
extern "C" bool lobbyGamePlanEnabled(void) { return s_gpEnabled; }
extern "C" void lobbyGamePlanSetEnabled(bool on) { s_gpEnabled = on; }
void lobbyGamePlanReset(void) {}
void lobbyGamePlanFeed(const void *, size_t, const char *) {}
void lobbyGamePlanRenderButton(float) {}
void lobbyGamePlanRenderModal(float) {}
bool lobbyGamePlanPopupOpen(void) { return false; }

#endif /* BOLO_LOBBY_REEL */
