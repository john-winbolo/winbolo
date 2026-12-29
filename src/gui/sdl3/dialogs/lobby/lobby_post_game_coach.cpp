/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lobby_post_game_coach.cpp — the recap's Post-Game Coach: a few short coach pages, each
 * one thing that cost the round or went well with the replay at its moment,
 * and the numbers behind them.
 *
 * The numbers are post_game_coach.c's, worked out from the round's recording: the
 * same bytes the replay reel plays. lobbyRenderReel hands a copy over as it
 * opens the reel (lobbyCoachFeed) and a worker thread reads it, so the
 * frame that opens the recap does not wait. The coaching belongs to the summary
 * on screen and goes when the reel does (lobbyCoachReset, from
 * lobbyReelEnd).
 *
 * The recap has one "Post-Game Coach" button, and the coach is a popup of its own.
 * It opens on the coach: a page for each of the few things post_game_coach_pages.c
 * ranked as having cost the round most, with Back and Next, and what went
 * well. "See the numbers" swaps the coach for the views of numbers, which
 * have a button for each view along the top. The round's reel is on the
 * left either way. There is one embedded viewer and the recap's reel is it,
 * so while the popup is up the reel is drawn here and not in the recap
 * (lobbyReelRenderForCoach); a coach page moves it to its moment and
 * place as the page is turned to, and draws its marks over the picture.
 * There is no coaching, and so no button, for a spectator, an open game, a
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
#include "lobby_post_game_coach.h"
#include "../../wb_theme.h"
#include "../dialog_footer.h"  /* WBUI::DialogFooter — the Close row and its Esc binding */

#include "client_sim.h"
#include "../../../../bolo/public/post_game_coach.h"
#include "../../../lang.h"

#if BOLO_LOBBY_REEL

/* Where the bands of winning sides are read from. */
static const char *const COACH_BANDS_PATH = "data/post_game_coach_bands.txt";

/* Your side and theirs, as the reel draws them. */
static const ImU32 COACH_COL_YOURS  = IM_COL32(96, 200, 112, 255);
static const ImU32 COACH_COL_THEIRS = IM_COL32(228, 96, 84, 255);
static const ImU32 COACH_COL_OPEN   = IM_COL32(74, 98, 132, 255);
static const ImU32 COACH_COL_WAR    = IM_COL32(150, 112, 52, 255);
static const ImU32 COACH_COL_CLOSED = IM_COL32(132, 66, 74, 255);
static const ImU32 COACH_COL_GOOD   = IM_COL32(96, 200, 112, 255);
static const ImU32 COACH_COL_BAD    = IM_COL32(236, 150, 72, 255);
static const ImU32 COACH_COL_MID    = IM_COL32(200, 200, 120, 255);
static const ImU32 COACH_COL_LOST   = IM_COL32(232, 84, 72, 255);
static const ImU32 COACH_COL_FIX    = IM_COL32(200, 56, 48, 255);

/* Text sizes against the style's own: the headline and the small print. */
static const float COACH_FONT_BIG   = 1.6f;
static const float COACH_FONT_SMALL = 0.85f;

enum CoachView { COACH_VIEW_ROUND = 0, COACH_VIEW_SPIKES, COACH_VIEW_STAGES };

enum CoachStatus { COACH_STATUS_NONE = 0, COACH_STATUS_WORKING, COACH_STATUS_READY };

struct CoachState {
    std::atomic<int> status{COACH_STATUS_NONE};
#ifndef __EMSCRIPTEN__
    std::thread      worker;
#endif
    uint8_t         *bytes = nullptr;   /* the worker's own copy of the recording */
    size_t           len = 0;
    char             viewer[64] = "";
    CoachRound        *round = nullptr;    /* written by the worker, read once status is READY */
    bool             wantOpen = false;  /* the recap's button was pressed */
    bool             open = false;      /* the popup is up, and has the reel */
    int              view = COACH_VIEW_ROUND;
    bool             numbers = false;   /* the views of numbers are up, not the coach */
    bool             team = false;      /* the coach's pages are the team's, not the player's own */
    CoachPages    coach = {};        /* the coach's pages, worked out as the popup opens */
    int              page = 0;          /* the coach's page showing */
    int              seekedPage = -1;   /* the page the reel was last moved for */
    int              well = -1;         /* on the What went well page, the line the reel shows */
    ImVec2           reelRect = {};     /* the reel's size in the popup on the last frame */
    float            underExtra = 0.0f; /* what the column under the reel took past its estimate */
    bool             reelResized = false; /* it changed size this frame */
    int              stage = -1;        /* the one stage card showing on a small screen; -1 picks */
};

static CoachState s_coach;

/* The Settings switch. Kept across rounds, saved by gamefront.c. */
static bool s_coachEnabled = true;

/* The bands file, read the first time the coaching is drawn. */
static CoachBands s_coachBands;
static bool          s_coachBandsTried = false;

extern "C" bool lobbyCoachEnabled(void) {
    return s_coachEnabled;
}

extern "C" void lobbyCoachSetEnabled(bool on) {
    s_coachEnabled = on;
}

static void coachWork(void) {
    CoachOptions opt = {};
    opt.viewerName = s_coach.viewer;
    coachRoundFromWbv(s_coach.bytes, s_coach.len, &opt, s_coach.round);
    s_coach.status.store(COACH_STATUS_READY, std::memory_order_release);
}

void lobbyCoachReset(void) {
#ifndef __EMSCRIPTEN__
    if (s_coach.worker.joinable()) s_coach.worker.join();
#endif
    free(s_coach.bytes);
    free(s_coach.round);
    s_coach.bytes = nullptr;
    s_coach.round = nullptr;
    s_coach.len = 0;
    s_coach.viewer[0] = '\0';
    /* open stays as it is: a popup that is up closes itself the next time it
       is drawn, on finding nothing to coach. */
    s_coach.wantOpen = false;
    s_coach.status.store(COACH_STATUS_NONE, std::memory_order_release);
}

void lobbyCoachFeed(const void *wbv, size_t len, const char *viewerName) {
    lobbyCoachReset();
    if (!s_coachEnabled || wbv == nullptr || len == 0 || viewerName == nullptr ||
        viewerName[0] == '\0') {
        return;
    }
    s_coach.bytes = (uint8_t *)malloc(len);
    s_coach.round = (CoachRound *)calloc(1, sizeof(CoachRound));
    if (s_coach.bytes == nullptr || s_coach.round == nullptr) {
        lobbyCoachReset();
        return;
    }
    memcpy(s_coach.bytes, wbv, len);
    s_coach.len = len;
    SDL_strlcpy(s_coach.viewer, viewerName, sizeof(s_coach.viewer));
    s_coach.status.store(COACH_STATUS_WORKING, std::memory_order_release);
#ifndef __EMSCRIPTEN__
    s_coach.worker = std::thread(coachWork);
#else
    coachWork();
#endif
}

/* The round worked out, once the worker has one for this round. */
static const CoachRound *coachReady(void) {
    if (!s_coachEnabled) return nullptr;
    if (s_coach.status.load(std::memory_order_acquire) != COACH_STATUS_READY) return nullptr;
    if (s_coach.round == nullptr || s_coach.round->fail != COACH_OK) return nullptr;
    return s_coach.round;
}

static void coachLoadBands(void) {
    if (s_coachBandsTried) return;
    s_coachBandsTried = true;
    size_t len = 0;
    void *text = SDL_LoadFile(COACH_BANDS_PATH, &len);
    if (text != nullptr) {
        coachBandsParse((const char *)text, len, &s_coachBands);
        SDL_free(text);
    }
}

/* ── small pieces ───────────────────────────────────────────────── */

/* m:ss of round time, into one of a few buffers so a sentence can hold two. */
static const char *coachClock(uint32_t ms) {
    static char buf[4][16];
    static int  next = 0;
    char *out = buf[next];
    next = (next + 1) % 4;
    unsigned secs = (unsigned)(ms / 1000u);
    snprintf(out, sizeof(buf[0]), "%u:%02u", secs / 60u, secs % 60u);
    return out;
}

static void coachWrapped(const char *text) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

static void coachWrappedColored(ImU32 col, const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    coachWrapped(text);
    ImGui::PopStyleColor();
}

static void coachSay(langid id) {
    coachWrapped(langGetText(id));
}

static void coachSayNum(langid id, int a, int b = 0, int c = 0, int d = 0) {
    MessageArgs args = {};
    args.number = a;
    args.number2 = b;
    args.number3 = c;
    args.number4 = d;
    coachWrapped(langGetTextFmt(id, &args));
}

static void coachSayAt(langid id, uint32_t ms, int a = 0, int b = 0, uint32_t ms2 = COACH_NONE_MS) {
    MessageArgs args = {};
    SDL_strlcpy(args.string1, coachClock(ms), sizeof(args.string1));
    if (ms2 != COACH_NONE_MS) SDL_strlcpy(args.string2, coachClock(ms2), sizeof(args.string2));
    args.number = a;
    args.number2 = b;
    coachWrapped(langGetTextFmt(id, &args));
}

static void coachPushSmall(void) {
    ImGui::PushFont(NULL, ImGui::GetStyle().FontSizeBase * COACH_FONT_SMALL);
}

/* A word on a coloured tab, in the small print, on the line's text middle:
 * the FIX before a fix's heading and the Try: before its tip. */
static void coachChip(const char *text, ImU32 fill, ImU32 ink) {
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

/* A tick, drawn: the UI font has no glyph for one. Sized to a line. */
static void coachTick(ImU32 col) {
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
static const int COACH_PLACE_SQUARES = 14;
static const int COACH_PLACE_SPARE   = 4;
/* A pillbox's reach in squares when the round does not say. */
static const int COACH_CLOSED_REACH  = 8;

/* The reel zoomed in on a place: (x, y) in its middle, span squares of it
 * (0 for one spot) and what is round it in the picture. Nowhere shows the
 * whole map. */
static void coachShowPlace(int x, int y, int span) {
    if (x <= 0 || y <= 0) {
        lvEmbedShowWholeMap();
        return;
    }
    int squares = span + COACH_PLACE_SPARE;
    if (squares < COACH_PLACE_SQUARES) squares = COACH_PLACE_SQUARES;
    lvEmbedShowPlace(x, y, squares);
}

/* A "Watch" button: the reel goes to that moment, zoomed in on the place. */
static void coachWatch(const char *id, uint32_t ms, int x, int y, int span = 0) {
    if (!lvEmbedIsActive()) return;
    ImGui::PushID(id);
    if (ImGui::Button(langGetText(STR_COACH_WATCH))) {
        lvEmbedSeekToTime(ms);
        coachShowPlace(x, y, span);
    }
    ImGui::PopID();
}

/* A stage's name on its colour, and the time it ran. */
static void coachStageTitle(langid name, ImU32 col, uint32_t fromMs, uint32_t toMs) {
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
        ImGui::TextDisabled("%s - %s", coachClock(fromMs), coachClock(toMs));
    }
}

/* When the bases-closed-off stage starts: the first side closed off, never
 * before the opening ends. */
static uint32_t coachClosedStart(const CoachRound *g) {
    uint32_t c = g->closedMs[0] < g->closedMs[1] ? g->closedMs[0] : g->closedMs[1];
    if (c == COACH_NONE_MS) return g->durMs;
    return c < g->openEndMs ? g->openEndMs : c;
}

/* ── the stage band and chart ───────────────────────────────────── */

/* Height of the chart's plot under the stage band. */
static float coachChartPlotH(float s, bool compact) {
    return (compact ? 48.0f : 72.0f) * s;
}

static const langid kGpLegend[4] = { STR_COACH_LEGEND_YOURS, STR_COACH_LEGEND_THEIRS,
                                     STR_COACH_LEGEND_BROKEN, STR_COACH_LEGEND_SPIKE };

/* Width of one key item in the small print: its mark, a gap and its name. */
static float coachLegendItemW(int i) {
    coachPushSmall();
    const float lh = ImGui::GetTextLineHeight();
    const float w = lh + 3.0f + ImGui::CalcTextSize(langGetText(kGpLegend[i])).x;
    ImGui::PopFont();
    return w;
}

/* Lines the chart's key takes in a column this wide. */
static int coachLegendLines(float width) {
    const float gap = ImGui::GetStyle().ItemSpacing.x * 1.5f;
    int lines = 1;
    float x = 0.0f;
    for (int i = 0; i < 4; i++) {
        float need = coachLegendItemW(i);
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
static void coachChartKey(void) {
    const struct { ImU32 col; int mark; } key[4] = {
        { COACH_COL_YOURS, 0 }, { COACH_COL_THEIRS, 0 }, { IM_COL32(220, 220, 220, 255), 1 }, { COACH_COL_YOURS, 2 },
    };
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float gap = ImGui::GetStyle().ItemSpacing.x * 1.5f;
    coachPushSmall();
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

static void coachChart(const CoachRound *g, float s, bool compact) {
    const float w = ImGui::GetContentRegionAvail().x;
    const float bandH = ImGui::GetTextLineHeight() + 4.0f;
    const float chartH = coachChartPlotH(s, compact);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, bandH + chartH + 4.0f));
    if (w < 40.0f || g->durMs == 0 || g->nSamples < 2) return;

    /* Clicking the chart moves the reel to that time. */
    if (ImGui::IsItemHovered() && lvEmbedIsActive()) {
        float ratio = (ImGui::GetIO().MousePos.x - p0.x) / w;
        if (ratio < 0.0f) ratio = 0.0f;
        if (ratio > 1.0f) ratio = 1.0f;
        ImGui::SetTooltip("%s", coachClock((uint32_t)(ratio * (float)g->durMs)));
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            lvEmbedSeekToTime((uint32_t)(ratio * (float)g->durMs));
        }
    }

    auto xAt = [&](uint32_t ms) { return p0.x + w * (float)ms / (float)g->durMs; };

    /* The stages. */
    const uint32_t closed = coachClosedStart(g);
    const struct { uint32_t from, to; ImU32 col; langid name; } stage[3] = {
        { 0, g->openEndMs, COACH_COL_OPEN, STR_COACH_STAGE_OPENING },
        { g->openEndMs, closed, COACH_COL_WAR, STR_COACH_STAGE_WAR },
        { closed, g->durMs, COACH_COL_CLOSED, STR_COACH_STAGE_CLOSED },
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
        ImU32 col = side == 0 ? COACH_COL_YOURS : COACH_COL_THEIRS;
        ImVec2 prev(xAt(0), yAt(g->pills[side][0]));
        for (int k = step; k < g->nSamples; k += step) {
            ImVec2 cur(xAt((uint32_t)k * COACH_SAMPLE_MS), yAt(g->pills[side][k]));
            dl->AddLine(prev, ImVec2(cur.x, prev.y), col, 2.0f);
            dl->AddLine(ImVec2(cur.x, prev.y), cur, col, 2.0f);
            prev = cur;
        }
    }
    /* Pill lines broken, and your spikes. */
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < g->nLineEvents[side]; i++) {
            const CoachLineEvent *e = &g->lineEvents[side][i];
            if (e->kind != COACH_LINE_BROKEN) continue;
            float x = xAt(e->ms);
            ImU32 col = side == 0 ? COACH_COL_YOURS : COACH_COL_THEIRS;
            dl->AddLine(ImVec2(x, top), ImVec2(x, bottom), col, 1.0f);
            dl->AddLine(ImVec2(x - 4, top + 2), ImVec2(x + 4, top + 10), col, 2.0f);
            dl->AddLine(ImVec2(x - 4, top + 10), ImVec2(x + 4, top + 2), col, 2.0f);
        }
    }
    for (int i = 0; i < g->nSpikes[0]; i++) {
        float x = xAt(g->spikes[0][i].ms);
        dl->AddTriangleFilled(ImVec2(x, bottom - 9), ImVec2(x - 4, bottom - 1), ImVec2(x + 4, bottom - 1),
                              COACH_COL_YOURS);
    }
    coachChartKey();
}

/* ── The round ──────────────────────────────────────────────────── */

/* "You won" or "You lost", large, in green or red. */
static void coachHeadline(const CoachRound *g) {
    const langid id = g->winner == 0 ? STR_COACH_H_WON : g->winner == 1 ? STR_COACH_H_LOST
                                                                          : STR_COACH_H_NONE;
    const ImU32 col = g->winner == 0 ? COACH_COL_GOOD : g->winner == 1 ? COACH_COL_LOST
                                                                    : ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PushFont(NULL, ImGui::GetStyle().FontSizeBase * COACH_FONT_BIG);
    coachWrappedColored(col, langGetText(id));
    ImGui::PopFont();
}

static void coachCardOpening(const CoachRound *g) {
    coachStageTitle(STR_COACH_STAGE_OPENING, COACH_COL_OPEN, 0, g->openEndMs);
    if (g->openEndMs >= g->durMs) {
        coachSay(STR_COACH_OPEN_NONE);
        return;
    }
    coachSayNum(STR_COACH_OPEN_BODY, g->basesAtOpen[0], g->pillsAtOpen[0], g->basesAtOpen[1],
             g->pillsAtOpen[1]);
    coachWatch("open", g->openEndMs > 5000u ? g->openEndMs - 5000u : 0, g->openX, g->openY);
}

static void coachCardWar(const CoachRound *g) {
    coachStageTitle(STR_COACH_STAGE_WAR, COACH_COL_WAR, g->openEndMs, coachClosedStart(g));
    const bool mine = g->lineFormedMs[0] != COACH_NONE_MS, theirs = g->lineFormedMs[1] != COACH_NONE_MS;
    if (mine && theirs) {
        coachSayAt(STR_COACH_WAR_LINES_BOTH, g->lineFormedMs[0], 0, 0, g->lineFormedMs[1]);
    } else if (mine) {
        coachSayAt(STR_COACH_WAR_LINE_YOURS, g->lineFormedMs[0]);
    } else if (theirs) {
        coachSayAt(STR_COACH_WAR_LINE_THEIRS, g->lineFormedMs[1]);
    } else {
        coachSay(STR_COACH_WAR_NO_LINES);
    }
    if (g->lineBrokenMs[0] != COACH_NONE_MS) coachSayAt(STR_COACH_WAR_YOURS_BROKEN, g->lineBrokenMs[0]);
    if (g->lineBrokenMs[1] != COACH_NONE_MS) coachSayAt(STR_COACH_WAR_THEIRS_BROKEN, g->lineBrokenMs[1]);
    if ((mine || theirs) && g->lineBrokenMs[0] == COACH_NONE_MS && g->lineBrokenMs[1] == COACH_NONE_MS) {
        coachSay(STR_COACH_WAR_NOT_BROKEN);
    }
    if (g->stealShare[0].den > 0) {
        coachSayNum(STR_COACH_WAR_STEALS, g->stealShare[0].num, g->stealShare[1].num);
    }

    /* Watch the first break, from a minute before; else where a line formed. */
    const CoachLineEvent *seen = nullptr;
    for (int side = 0; side < 2 && seen == nullptr; side++) {
        for (int i = 0; i < g->nLineEvents[side]; i++) {
            if (g->lineEvents[side][i].kind == COACH_LINE_BROKEN) {
                seen = &g->lineEvents[side][i];
                break;
            }
        }
    }
    if (seen != nullptr) {
        coachWatch("war", seen->ms > 60000u ? seen->ms - 60000u : 0, seen->x, seen->y, seen->span);
    } else if (mine || theirs) {
        const CoachLineEvent *e = &g->lineEvents[mine ? 0 : 1][0];
        coachWatch("war", e->ms, e->x, e->y, e->span);
    }
}

static void coachCardClosed(const CoachRound *g) {
    coachStageTitle(STR_COACH_STAGE_CLOSED, COACH_COL_CLOSED, coachClosedStart(g), g->durMs);
    if (g->closedMs[0] == COACH_NONE_MS && g->closedMs[1] == COACH_NONE_MS) {
        coachSay(STR_COACH_CLOSED_NONE);
        return;
    }
    if (g->closedMs[0] != COACH_NONE_MS) {
        coachSayAt(STR_COACH_CLOSED_YOU, g->closedMs[0], g->basesAtClosed[0], g->safeAtClosed[0]);
        coachWatch("closed0", g->closedMs[0], g->closedX[0], g->closedY[0]);
    }
    if (g->closedMs[1] != COACH_NONE_MS) {
        coachSayAt(STR_COACH_CLOSED_THEM, g->closedMs[1], g->basesAtClosed[1], g->safeAtClosed[1]);
        coachWatch("closed1", g->closedMs[1], g->closedX[1], g->closedY[1]);
    }
}

static void coachSpikes(const CoachRound *g) {
    if (g->nSpikes[0] == 0) {
        coachSay(STR_COACH_SPIKES_NONE);
        return;
    }
    const bool watch = lvEmbedIsActive();
    if (ImGui::BeginTable("##coachSpikes", watch ? 5 : 4,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn(langGetText(STR_COACH_SPIKES_COL_TIME), ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn(langGetText(STR_COACH_SPIKES_COL_WHERE));
        ImGui::TableSetupColumn(langGetText(STR_COACH_SPIKES_COL_SUPPORT));
        ImGui::TableSetupColumn(langGetText(STR_COACH_SPIKES_COL_RESULT));
        if (watch) ImGui::TableSetupColumn("##watch", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (int i = 0; i < g->nSpikes[0]; i++) {
            const CoachSpike *sp = &g->spikes[0][i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(coachClock(sp->ms));
            ImGui::TableNextColumn();
            coachSay(sp->beside ? STR_COACH_SPIKE_BESIDE : STR_COACH_SPIKE_NEAR);
            ImGui::TableNextColumn();
            coachSay(sp->alone ? STR_COACH_SPIKE_ALONE : STR_COACH_SPIKE_WITH);
            ImGui::TableNextColumn();
            if (sp->taker == COACH_TAKER_STANDING) {
                coachSay(STR_COACH_SPIKE_STOOD);
            } else {
                coachSayAt(sp->taker == COACH_TAKER_ENEMY ? STR_COACH_SPIKE_TAKEN
                        : sp->taker == COACH_TAKER_OWN ? STR_COACH_SPIKE_BACK
                                                    : STR_COACH_SPIKE_DEAD,
                        sp->lifeMs);
            }
            if (watch) {
                ImGui::TableNextColumn();
                char id[16];
                snprintf(id, sizeof(id), "spike%d", i);
                coachWatch(id, sp->ms > 3000u ? sp->ms - 3000u : 0, sp->x, sp->y);
            }
        }
        ImGui::EndTable();
    }
}

static void coachTeam(const CoachRound *g) {
    ImGui::SeparatorText(langGetText(STR_COACH_TEAM_TITLE));
    /* The number columns as wide as their headings, the names what is left. */
    if (!ImGui::BeginTable("##coachTeam", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        return;
    }
    ImGui::TableSetupColumn(langGetText(STR_COACH_TEAM_COL_PLAYER), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(langGetText(STR_COACH_TEAM_COL_TAKEN));
    ImGui::TableSetupColumn(langGetText(STR_COACH_TEAM_COL_PLACED));
    ImGui::TableSetupColumn(langGetText(STR_COACH_TEAM_COL_TANKS));
    ImGui::TableHeadersRow();
    for (int i = 0; i < COACH_SLOTS; i++) {
        const CoachPlayer *pl = &g->players[i];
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
static bool coachViewButton(const char *label, bool current) {
    if (current) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    bool hit = ImGui::Button(label);
    if (current) ImGui::PopStyleColor();
    return hit;
}

/* The stage most worth a look, for a screen that shows one card. */
static int coachHeadlineStage(const CoachRound *g) {
    if (g->lineBrokenMs[0] != COACH_NONE_MS || g->lineBrokenMs[1] != COACH_NONE_MS) return 1;
    if (g->closedMs[0] != COACH_NONE_MS || g->closedMs[1] != COACH_NONE_MS) return 2;
    return 0;
}

/* The headline and a card for each stage, then the team's table. A small
 * screen has room for one card: a button for each stage picks it, and the
 * table is with the spikes. */
static void coachViewRound(const CoachRound *g, bool compact) {
    coachHeadline(g);
    ImGui::Spacing();
    if (!compact) {
        coachCardOpening(g);
        ImGui::Spacing();
        coachCardWar(g);
        ImGui::Spacing();
        coachCardClosed(g);
        coachTeam(g);
        return;
    }
    if (s_coach.stage < 0 || s_coach.stage > 2) s_coach.stage = coachHeadlineStage(g);
    static const langid names[3] = { STR_COACH_STAGE_OPENING, STR_COACH_STAGE_WAR,
                                     STR_COACH_STAGE_CLOSED };
    for (int i = 0; i < 3; i++) {
        if (i > 0) ImGui::SameLine();
        if (coachViewButton(langGetText(names[i]), s_coach.stage == i)) s_coach.stage = i;
    }
    ImGui::Spacing();
    if (s_coach.stage == 0) coachCardOpening(g);
    else if (s_coach.stage == 1) coachCardWar(g);
    else coachCardClosed(g);
}

/* ── How each stage went ────────────────────────────────────────── */

/* Set while the rows are drawn on a small screen, where the gap above each
 * row is what would put the last one below the fold. */
static bool s_coachTightRows = false;

/* A small arrow pointing right, a line high: "this way is better". */
static void coachBetterArrow(ImU32 col) {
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
static void coachStagesKey(bool bands) {
    coachPushSmall();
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
        ImGui::TextDisabled("%s", langGetText(STR_COACH_STAGES_LEGEND));
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 3.0f);
    }
    coachBetterArrow(ImGui::GetColorU32(ImGuiCol_TextDisabled));
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::TextDisabled("%s", langGetText(STR_COACH_STAGES_BETTER));
    ImGui::PopFont();
}

/* One row: what it measures, then your side's count and a bar from none to
 * all with your side marked and, when there is one, the winning sides'
 * range. Every bar runs from worse on the left to better on the right, so a
 * row where less is better is drawn the other way round. asShare shows a
 * share of the round's time, whose count is of samples and means nothing to
 * a player. */
static void coachRow(langid label, const CoachShare *v, const CoachBand *band, bool higherIsBetter,
                  bool asShare = false) {
    if (!s_coachTightRows) ImGui::Spacing();
    coachSay(label);
    if (v->den == 0) {
        ImGui::TextDisabled("%s", langGetText(STR_COACH_ROW_NONE));
        return;
    }
    const int pct = (int)(100u * v->num / v->den);
    /* The counts in a column of their own, so the bars all start together. */
    MessageArgs wide = {};
    wide.number = 888;
    wide.number2 = 888;
    const float valueW = ImGui::CalcTextSize(langGetTextFmt(STR_COACH_ROW_OF, &wide)).x;
    char value[64];
    if (asShare) {
        snprintf(value, sizeof(value), "%d%%", pct);
    } else {
        MessageArgs args = {};
        args.number = v->num;
        args.number2 = v->den;
        SDL_strlcpy(value, langGetTextFmt(STR_COACH_ROW_OF, &args), sizeof(value));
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
        mark = at >= lo ? COACH_COL_GOOD : COACH_COL_BAD;
    }
    float x = p.x + w * (float)across(pct) / 100.0f;
    dl->AddCircleFilled(ImVec2(x, p.y + h * 0.5f), h * 0.5f + 1.0f, IM_COL32(20, 20, 20, 255));
    dl->AddCircleFilled(ImVec2(x, p.y + h * 0.5f), h * 0.5f - 1.0f, mark);
}

/* The rows, stage by stage. A small screen gives them the popup's whole
 * width in two columns; there is no Watch button here to need the reel. */
static void coachViewStages(const CoachRound *g, bool compact) {
    coachLoadBands();
    const int shape = g->equalSides;
    /* Sides of one, two or three, and only a size the file has games for. */
    const bool bands = shape >= 1 && shape <= 3 && s_coachBands.loaded && s_coachBands.games[shape] > 0;
    auto band = [&](CoachBandRow row) -> const CoachBand * {
        return bands ? &s_coachBands.band[shape][row] : nullptr;
    };
    auto war = [&]() {
        coachStageTitle(STR_COACH_STAGE_WAR, COACH_COL_WAR, 0, 0);
        coachRow(STR_COACH_ROW_STEAL, &g->stealShare[0], band(COACH_BAND_STEAL_SHARE), true);
        coachRow(STR_COACH_ROW_DEAD, &g->deadLost[0], band(COACH_BAND_DEAD_LOST), false);
        coachRow(STR_COACH_ROW_LONE, &g->lonePlaced[0], nullptr, false);
    };
    auto closed = [&]() {
        coachStageTitle(STR_COACH_STAGE_CLOSED, COACH_COL_CLOSED, 0, 0);
        coachRow(STR_COACH_ROW_FEWSAFE, &g->fewSafe[0], band(COACH_BAND_FEW_SAFE), false, true);
    };

    coachStagesKey(bands);
    ImGui::Spacing();
    if (!compact) {
        war();
        ImGui::Spacing();
        closed();
        return;
    }
    if (!ImGui::BeginTable("##coachStageCols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextRow();
    s_coachTightRows = true;
    ImGui::TableNextColumn();
    war();
    ImGui::TableNextColumn();
    closed();
    s_coachTightRows = false;
    ImGui::EndTable();
}

/* ── the coach ──────────────────────────────────────────────────── */

/* One page: a thing to fix, or what went well. */
struct CoachPage {
    bool                     well;
    const CoachItem *fix;       /* the fix, on a fix page */
};

/* The pages in the order they are read. A side that did not win reads what
 * to fix, biggest first, and ends on what went well; a side that won starts
 * with what went well and ends on its one thing to work on. The player's own
 * pages are in the first order whoever won. */
static int coachPageList(const CoachRound *g, const CoachPages *c, CoachPage out[COACH_FIX_MAX + 1]) {
    int n = 0;
    const bool won = g->winner == 0 && !c->self;
    if (won && c->nWell > 0) out[n++] = { true, nullptr };
    for (int i = 0; i < c->nFix; i++) out[n++] = { false, &c->fix[i] };
    if (!won && c->nWell > 0) out[n++] = { true, nullptr };
    return n;
}

/* Works out the player's own pages, or their team's, and starts at the first. */
static void coachUsePages(const CoachRound *g, bool team) {
    s_coach.team = team;
    s_coach.page = 0;
    s_coach.seekedPage = -1;
    s_coach.well = -1;
    if (team) coachPagesBuild(g, &s_coach.coach);
    else coachSelfPagesBuild(g, &s_coach.coach);
}

/* The page showing, with the page number kept in range; NULL when the
 * coach has no pages. *count is how many there are. */
static const CoachPage *coachPageCurrent(const CoachRound *g, int *count) {
    static CoachPage pages[COACH_FIX_MAX + 1];
    const int n = coachPageList(g, &s_coach.coach, pages);
    if (count != nullptr) *count = n;
    if (n == 0) return nullptr;
    if (s_coach.page < 0) s_coach.page = 0;
    if (s_coach.page >= n) s_coach.page = n - 1;
    return &pages[s_coach.page];
}

/* The first thing that went well with a moment of its own, or -1. */
static int coachFirstWellMoment(const CoachPages *c) {
    for (int i = 0; i < c->nWell; i++) {
        if (c->well[i].ms != COACH_NONE_MS) return i;
    }
    return -1;
}

/* Where the reel is for a page: the fix's moment, or the line of what went
 * well picked. NULL for a page with no moment. */
static const CoachItem *coachPageMoment(const CoachPage *pg) {
    if (pg == nullptr) return nullptr;
    if (!pg->well) return pg->fix;
    if (s_coach.well >= 0 && s_coach.well < s_coach.coach.nWell && s_coach.coach.well[s_coach.well].ms != COACH_NONE_MS) {
        return &s_coach.coach.well[s_coach.well];
    }
    return nullptr;
}

/* The reel zoomed in on where a coach page's moment happened, or out to the
 * whole map for a page with no place. */
static void coachPageShowPlace(const CoachItem *it) {
    if (!lvEmbedIsActive()) return;
    if (it == nullptr || it->ms == COACH_NONE_MS) {
        lvEmbedShowWholeMap();
        return;
    }
    /* Bases closed off: far enough out to show the reach of the pillboxes
       over them, which the page's shading draws. */
    int span = it->span;
    const bool fix = it >= s_coach.coach.fix && it < s_coach.coach.fix + s_coach.coach.nFix;
    if (fix && !s_coach.coach.self && it->kind == COACH_FIX_CLOSED && span < 2 * COACH_CLOSED_REACH) span = 2 * COACH_CLOSED_REACH;
    /* The player's own: close enough to follow the tank, far enough to show
       what could hit it. */
    if (fix && s_coach.coach.self && span < COACH_CLOSED_REACH) span = COACH_CLOSED_REACH;
    coachShowPlace(it->x, it->y, span);
}

/* The reel at a coach page's moment, zoomed in on where it happened. */
static void coachPageSeek(const CoachItem *it) {
    if (!lvEmbedIsActive()) return;
    if (it != nullptr && it->ms != COACH_NONE_MS) lvEmbedSeekToTime(it->ms);
    coachPageShowPlace(it);
}

/* The same for one of the player's own fixes, with how often it happened and
 * when. */
static void coachSelfFixText(const CoachItem *it, langid *title, char *body, size_t bodySz, langid *tip) {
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
    SDL_strlcpy(args.string2, coachClock(it->atMs), sizeof(args.string2));
    SDL_strlcat(body, " ", bodySz);
    SDL_strlcat(body, langGetTextFmt(it->b <= 1 ? STR_COACH_SELF_ONCE
                                      : it->kind == COACH_SELF_WATER ? STR_COACH_SELF_TIMES_FIRST
                                                                     : STR_COACH_SELF_TIMES, &args), bodySz);
}

/* The heading, what happened and what to try for one fix; tip is 0 for a
 * fix with nothing to try. */
static void coachPageFixText(const CoachItem *it, langid *title, char *body, size_t bodySz, langid *tip) {
    if (s_coach.coach.self) {
        coachSelfFixText(it, title, body, bodySz, tip);
        return;
    }
    MessageArgs args = {};
    langid b = 0;
    args.number = it->a;
    args.number2 = it->b;
    *tip = 0;
    switch (it->kind) {
        case COACH_FIX_LINE_THIN:
            *title = STR_COACH_PAGE_THIN_T; b = STR_COACH_PAGE_THIN_B;
            break;
        case COACH_FIX_LINE_TANKS:
            *title = STR_COACH_PAGE_TANKS_T;
            b = it->variant ? STR_COACH_PAGE_TANKS_B_NONE : STR_COACH_PAGE_TANKS_B_OUT;
            *tip = STR_COACH_PAGE_TANKS_TIP;
            break;
        case COACH_FIX_LINE_BASES:
            *title = STR_COACH_PAGE_BASES_T;
            b = it->a == 0 ? STR_COACH_PAGE_BASES_B_NONE : STR_COACH_PAGE_BASES_B_ONE;
            *tip = STR_COACH_PAGE_BASES_TIP;
            break;
        case COACH_FIX_NO_LINE:
            *title = STR_COACH_PAGE_NOLINE_T; b = STR_COACH_PAGE_NOLINE_B;
            *tip = STR_COACH_PAGE_NOLINE_TIP;
            break;
        case COACH_FIX_DEAD_PILLS:
            *title = STR_COACH_PAGE_DEAD_T;
            b = it->a == it->b ? STR_COACH_PAGE_DEAD_B_ALL : STR_COACH_PAGE_DEAD_B;
            *tip = STR_COACH_PAGE_DEAD_TIP;
            break;
        case COACH_FIX_CLOSED:
            *title = STR_COACH_PAGE_CLOSED_T; b = STR_COACH_PAGE_CLOSED_B;
            *tip = STR_COACH_PAGE_CLOSED_TIP;
            break;
        default:
            *title = STR_COACH_PAGE_OPEN_T; b = STR_COACH_PAGE_OPEN_B;
            break;
    }
    SDL_strlcpy(body, langGetTextFmt(b, &args), bodySz);
}

/* One thing that went well, as a short line. */
static const char *coachPageWellText(const CoachItem *it) {
    MessageArgs args = {};
    langid id;
    SDL_strlcpy(args.string2, coachClock(it->spanMs), sizeof(args.string2));
    args.number = it->a;
    args.number2 = it->b;
    if (s_coach.coach.self) {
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
    switch (it->kind) {
        case COACH_WELL_BROKE_LINE: id = STR_COACH_PAGE_W_BROKE; break;
        case COACH_WELL_LINE_HELD:  id = STR_COACH_PAGE_W_HELD; break;
        case COACH_WELL_KEPT_DEAD:  id = STR_COACH_PAGE_W_DEAD; break;
        case COACH_WELL_CLOSED:     id = STR_COACH_PAGE_W_CLOSED; break;
        case COACH_WELL_STEALS:     id = STR_COACH_PAGE_W_STEALS; break;
        case COACH_WELL_OPENING:    id = STR_COACH_PAGE_W_OPEN; break;
        default:                 id = STR_COACH_PAGE_W_SPIKE; break;
    }
    return langGetTextFmt(id, &args);
}

/* ── marks over the reel ────────────────────────────────────────── */

/* Points round each ring: enough to look round when the reel is close in. */
static const int COACH_RING_POINTS = 48;

/* A ring of `radius` squares round map point (cx, cy), in the picture: a
 * circle in 2D, the circle on the ground in 3D. fill 0 for none. False when
 * part of it could not be placed. */
static bool coachMarkRing(float cx, float cy, float radius, ImU32 line, float thick, ImU32 fill = 0) {
    ImVec2 pts[COACH_RING_POINTS];
    for (int i = 0; i < COACH_RING_POINTS; i++) {
        const float a = (float)i * 6.2831853f / (float)COACH_RING_POINTS;
        if (!lobbyReelMapToScreen(cx + radius * cosf(a), cy + radius * sinf(a), &pts[i])) return false;
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (fill != 0) dl->AddConvexPolyFilled(pts, COACH_RING_POINTS, fill);
    dl->AddPolyline(pts, COACH_RING_POINTS, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, thick + 2.0f);
    dl->AddPolyline(pts, COACH_RING_POINTS, line, ImDrawFlags_Closed, thick);
    return true;
}

/* A cross on a square, a little under a square wide. */
static void coachMarkCross(int x, int y, ImU32 col) {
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
static void coachMarkPin(int x, int y, ImU32 col) {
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
static void coachDrawMarks(const CoachRound *g, const CoachPage *pg) {
    ImVec2 lo, hi;
    if (pg == nullptr || !lobbyReelPictureRect(&lo, &hi)) return;
    const CoachItem *it = coachPageMoment(pg);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(lo, hi, true);

    if (!pg->well && it != nullptr && s_coach.coach.self) {
        /* The reach of each pillbox that could hit them. */
        const CoachSelfThing *t = &g->self.fix[it->kind < COACH_SELF_COUNT ? it->kind : 0];
        for (int i = 0; i < t->nPills && i < COACH_SELF_PILLS_MAX; i++) {
            coachMarkRing((float)t->pillX[i] + 0.5f, (float)t->pillY[i] + 0.5f, (float)g->pillRange,
                       IM_COL32(232, 84, 72, 200), 2.0f, IM_COL32(232, 84, 72, 24));
        }
    } else if (!pg->well && it != nullptr) {
        const CoachWhy *y = &g->ownLine;
        switch (it->kind) {
            case COACH_FIX_LINE_THIN:
                for (int i = 0; i < y->weakPills && i < COACH_SLOTS; i++) {
                    coachMarkRing((float)y->weakX[i] + 0.5f, (float)y->weakY[i] + 0.5f, 1.1f, COACH_COL_LOST, 3.0f);
                }
                break;
            case COACH_FIX_DEAD_PILLS: {
                const int n = g->nDeadKept[0] > 0 ? g->nDeadKept[0] : 0;
                for (int i = 0; i < n; i++) coachMarkCross(g->deadKeptX[0][i], g->deadKeptY[0][i], COACH_COL_LOST);
                if (n == 0 && g->deadLostX[0] > 0) coachMarkCross(g->deadLostX[0], g->deadLostY[0], COACH_COL_LOST);
                break;
            }
            case COACH_FIX_CLOSED: {
                const float range = (float)(g->pillRange > 0 ? g->pillRange : COACH_CLOSED_REACH);
                for (int i = 0; i < g->nClosedPills[0]; i++) {
                    coachMarkRing((float)g->closedPillX[0][i] + 0.5f, (float)g->closedPillY[0][i] + 0.5f, range,
                               IM_COL32(232, 84, 72, 200), 2.0f, IM_COL32(232, 84, 72, 34));
                }
                break;
            }
            case COACH_FIX_LINE_BASES:
                if (y->safeBasesNear > 0 && y->safeBaseX > 0) coachMarkPin(y->safeBaseX, y->safeBaseY, COACH_COL_GOOD);
                else if (it->x > 0) coachMarkPin(it->x, it->y, COACH_COL_BAD);
                break;
            default:
                break;
        }
    }

    /* The place itself, pulsing so the eye finds it. */
    if (it != nullptr && it->ms != COACH_NONE_MS && it->x > 0) {
        const float t = (float)ImGui::GetTime();
        const float pulse = 0.5f + 0.5f * sinf(t * 4.0f);
        /* Round a spot, or the middle of a line: a ring round a whole long
           line would fill the picture and say nothing. */
        float r = it->span > 0 && !s_coach.coach.self ? SDL_min((float)it->span * 0.5f + 1.5f, 4.0f) : 2.0f;
        r *= 1.0f + 0.12f * pulse;
        const int alpha = 150 + (int)(105.0f * pulse);
        coachMarkRing((float)it->x + 0.5f, (float)it->y + 0.5f, r, IM_COL32(255, 230, 90, alpha), 2.5f);
    }
    dl->PopClipRect();
}

/* The coach: one page at a time, each one thing with the replay at its
 * moment, and Back and Next under it. */
static void coachViewPages(const CoachRound *g) {
    const CoachPages *c = &s_coach.coach;
    int n = 0;
    const CoachPage *pg = coachPageCurrent(g, &n);
    coachHeadline(g);
    ImGui::Spacing();
    if (pg == nullptr) {
        coachSay(s_coach.coach.self ? STR_COACH_SELF_NOTHING_BIG : STR_COACH_PAGE_NOTHING);
        return;
    }
    /* A page turned to shows its moment without being asked. */
    if (s_coach.seekedPage != s_coach.page && lvEmbedIsActive()) {
        s_coach.seekedPage = s_coach.page;
        s_coach.well = pg->well ? coachFirstWellMoment(c) : -1;
        coachPageSeek(coachPageMoment(pg));
    } else if (s_coach.reelResized) {
        /* The reel keeps its top left corner when it changes size, so the
           place goes back to the middle of it. */
        coachPageShowPlace(coachPageMoment(pg));
    }

    if (pg->well) {
        coachWrappedColored(COACH_COL_GOOD, langGetText(STR_COACH_PAGE_LABEL_WELL));
        ImGui::Spacing();
        const float tickW = ImGui::GetTextLineHeight() + 4.0f;
        for (int i = 0; i < c->nWell; i++) {
            const CoachItem *it = &c->well[i];
            ImGui::PushID(i);
            coachTick(COACH_COL_GOOD);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + tickW);
            const char *text = coachPageWellText(it);
            if (lvEmbedIsActive()) {
                /* A line with a moment of its own takes the reel there; one
                   with none, such as a count over the round, shows the whole
                   map. */
                if (ImGui::Selectable(text, s_coach.well == i, ImGuiSelectableFlags_None,
                                      ImVec2(ImGui::CalcTextSize(text).x, 0.0f))) {
                    s_coach.well = i;
                    coachPageSeek(it);
                }
            } else {
                ImGui::TextUnformatted(text);
            }
            ImGui::PopID();
        }
    } else {
        langid title = 0, tip = 0;
        char body[400];
        coachPageFixText(pg->fix, &title, body, sizeof(body), &tip);
        coachChip(langGetText(STR_COACH_PAGE_FIX), COACH_COL_FIX, IM_COL32(255, 255, 255, 255));
        coachWrapped(langGetText(title));
        coachWrappedColored(ImGui::GetColorU32(ImGuiCol_TextDisabled), body);
        if (tip != 0) {
            ImGui::Spacing();
            coachChip(langGetText(STR_COACH_PAGE_TRY), 0, COACH_COL_MID);
            coachWrappedColored(COACH_COL_MID, langGetText(tip));
        }
    }

    /* Back, the page count, Next, and Replay for the moment again: along the
       bottom of the column, so they stay where they are from page to page. */
    {
        const float rowY = ImGui::GetWindowHeight() - ImGui::GetFrameHeightWithSpacing() -
                           ImGui::GetStyle().WindowPadding.y;
        if (ImGui::GetCursorPosY() < rowY) ImGui::SetCursorPosY(rowY);
    }
    ImGui::BeginDisabled(s_coach.page == 0);
    if (ImGui::Button(langGetText(STR_COACH_PAGE_BACK))) s_coach.page--;
    ImGui::EndDisabled();
    ImGui::SameLine();
    {
        MessageArgs args = {};
        args.number = s_coach.page + 1;
        args.number2 = n;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(langGetTextFmt(STR_COACH_PAGE_PAGE_OF, &args));
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(s_coach.page >= n - 1);
    if (ImGui::Button(langGetText(STR_COACH_PAGE_NEXT))) s_coach.page++;
    ImGui::EndDisabled();
    const CoachItem *moment = coachPageMoment(pg);
    if (moment != nullptr && moment->ms != COACH_NONE_MS && lvEmbedIsActive()) {
        ImGui::SameLine();
        if (ImGui::Button(langGetText(STR_COACH_PAGE_REPLAY))) coachPageSeek(moment);
    }
}

/* ── the popup ──────────────────────────────────────────────────── */

#define COACH_POPUP_ID "###postgamecoach"

bool lobbyCoachPopupOpen(void) {
    return s_coach.open;
}

void lobbyCoachRenderButton(float s) {
    (void)s;
    if (coachReady() == nullptr) return;
    if (ImGui::Button(langGetText(STR_COACH_BTN), ImVec2(-FLT_MIN, 0.0f))) {
        s_coach.wantOpen = true;
    }
    imguiHelpTooltip(langGetText(STR_COACH_BTN_TIP));
}

/* The left column: the round's reel, which the popup has for as long as it is
 * up, with the coach page's marks over it, and under it the stage band and
 * chart, which a click also seeks. */
static void coachReelColumn(const CoachRound *g, float s, bool compact) {
    const ImGuiStyle &st = ImGui::GetStyle();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    coachPushSmall();
    const float keyH = ImGui::GetTextLineHeightWithSpacing() * (float)coachLegendLines(avail.x);
    ImGui::PopFont();
    /* What the transport row, the chart and its key need under the picture. */
    const float under = ImGui::GetFrameHeightWithSpacing() +
                        ImGui::GetTextLineHeight() + 4.0f + coachChartPlotH(s, compact) + 4.0f + st.ItemSpacing.y +
                        keyH + st.ItemSpacing.y + s_coach.underExtra;
    ImVec2 rect(avail.x, avail.y - under);
    if (rect.y > rect.x) rect.y = rect.x;
    if (rect.x < 1.0f) rect.x = 1.0f;
    if (rect.y < 1.0f) rect.y = 1.0f;
    s_coach.reelResized = rect.x != s_coach.reelRect.x || rect.y != s_coach.reelRect.y;
    s_coach.reelRect = rect;
    if (!lobbyReelRenderForCoach(rect)) {
        ImGui::Dummy(rect);
    } else if (!s_coach.numbers) {
        /* Drawn over the picture, then back to where the reel left off. */
        const ImVec2 after = ImGui::GetCursorScreenPos();
        coachDrawMarks(g, coachPageCurrent(g, nullptr));
        ImGui::SetCursorScreenPos(after);
    }
    coachChart(g, s, compact);
    /* The transport row is taller on some screens (a Steam Deck's larger
       buttons) than the estimate above: what ran past the column's foot is
       taken off the picture from the next frame, so the chart's key shows. */
    const float over = ImGui::GetCursorPosY() + st.WindowPadding.y - ImGui::GetWindowHeight();
    if (over > 0.5f && s_coach.underExtra < 200.0f) s_coach.underExtra += over;
}

void lobbyCoachRenderModal(float s) {
    if (s_coach.wantOpen) {
        s_coach.wantOpen = false;
        if (coachReady() != nullptr) {
            s_coach.open = true;
            s_coach.view = COACH_VIEW_ROUND;
            s_coach.numbers = false;
            s_coach.reelRect = ImVec2(0.0f, 0.0f);
            s_coach.underExtra = 0.0f;
            coachUsePages(coachReady(), false);
            s_coach.stage = -1;
            ImGui::OpenPopup(COACH_POPUP_ID);
        }
    }
    if (!s_coach.open) return;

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
    SDL_snprintf(title, sizeof(title), "%s%s", langGetText(STR_COACH_BTN), COACH_POPUP_ID);
    bool open = true;
    if (!ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar)) {
        /* Not begun means it is closed: the title bar's X, or an Escape or the
           controller's back button that reached the popup itself. */
        s_coach.open = false;
        return;
    }
    /* The round this was the coaching for has gone: the lobby moved on. */
    const CoachRound *g = coachReady();
    if (g == nullptr) {
        s_coach.open = false;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    /* Along the top: the coach has a button to the numbers; the numbers have
       one back to the coach, one to the team's advice and one for each of
       their views. */
    if (!s_coach.numbers) {
        if (s_coach.team) {
            if (ImGui::Button(langGetText(STR_COACH_PAGE_BTN_COACH))) coachUsePages(g, false);
            ImGui::SameLine();
        }
        if (ImGui::Button(langGetText(STR_COACH_PAGE_BTN_NUMBERS))) s_coach.numbers = true;
    } else {
        if (ImGui::Button(langGetText(STR_COACH_PAGE_BTN_COACH))) {
            s_coach.numbers = false;
            /* Back on the coach, the reel goes back to the page's moment. */
            if (s_coach.team) coachUsePages(g, false);
            s_coach.seekedPage = -1;
        }
        ImGui::SameLine();
        if (ImGui::Button(langGetText(STR_COACH_SELF_BTN_TEAM))) {
            s_coach.numbers = false;
            coachUsePages(g, true);
        }
        const struct { int view; langid label; langid tip; } views[3] = {
            { COACH_VIEW_ROUND, STR_COACH_VIEW_ROUND, 0 },
            { COACH_VIEW_SPIKES, STR_COACH_SPIKES_TITLE, STR_COACH_SPIKES_INTRO },
            { COACH_VIEW_STAGES, STR_COACH_VIEW_STAGES, 0 },
        };
        for (int i = 0; i < 3; i++) {
            ImGui::SameLine();
            if (coachViewButton(langGetText(views[i].label), s_coach.view == views[i].view)) {
                s_coach.view = views[i].view;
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
    const bool wide = compact && s_coach.numbers && s_coach.view == COACH_VIEW_STAGES;
    if (!wide) {
        /* The coach needs a few lines beside the reel, so the reel has most
           of the width; the numbers need room for their tables. */
        float leftW = room.x * (s_coach.numbers ? 0.42f : 0.60f);
        if (s_coach.numbers && leftW > bodyH) leftW = bodyH;
        ImGui::BeginChild("##coachReel", ImVec2(leftW, bodyH), ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        coachReelColumn(g, s, compact);
        ImGui::EndChild();
        ImGui::SameLine();
    }
    ImGui::BeginChild("##coachView", ImVec2(0.0f, bodyH), ImGuiChildFlags_NavFlattened);
    if (!s_coach.numbers) {
        coachViewPages(g);
    } else if (s_coach.view == COACH_VIEW_SPIKES) {
        coachSpikes(g);
        if (compact) coachTeam(g);
    } else if (s_coach.view == COACH_VIEW_STAGES) {
        coachViewStages(g, compact);
    } else {
        coachViewRound(g, compact);
    }
    ImGui::EndChild();

    if (WBUI::DialogFooter(/*cancelLabel*/ nullptr, /*confirmLabel*/ langGetText(STR_CLOSE)) !=
            WBUI::FOOTER_NONE ||
        !open) {
        s_coach.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

#else /* !BOLO_LOBBY_REEL */

static bool s_coachEnabled = true;
extern "C" bool lobbyCoachEnabled(void) { return s_coachEnabled; }
extern "C" void lobbyCoachSetEnabled(bool on) { s_coachEnabled = on; }
void lobbyCoachReset(void) {}
void lobbyCoachFeed(const void *, size_t, const char *) {}
void lobbyCoachRenderButton(float) {}
void lobbyCoachRenderModal(float) {}
bool lobbyCoachPopupOpen(void) { return false; }

#endif /* BOLO_LOBBY_REEL */
