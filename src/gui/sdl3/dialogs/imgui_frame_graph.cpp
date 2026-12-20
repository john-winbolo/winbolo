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
 * Name:          imgui_frame_graph.cpp
 * Purpose:       See imgui_frame_graph.h.
 *********************************************************/

#include "imgui_frame_graph.h"

#include "imgui.h"

#include "../frame_limit.h"  /* frameLimitWindowRefreshHz, framePacingRefreshKnown */
#include "../wb_theme.h"

#include "../../lang.h"

/* A frame at or under this is a 60 a second frame, and at or under the
   second a 30 a second one: the two fixed guide lines, with a little room
   for a frame that lands a hair over its interval. */
#define FG_MS_60 16.7f
#define FG_MS_30 33.4f
#define FG_ROOM  1.03f

/* The figures under a strip change four times a second, not every frame,
   so they can be read. */
#define FG_FIGURES_MS 250

typedef struct {
    Uint64 at;
    char   text[192];
} FigureLine;

/* The display's interval in milliseconds, 0 when it is not known
   (framePacingRefreshKnown). */
static float refreshMsOf(SDL_Window *window) {
    double hz = frameLimitWindowRefreshHz(window);
    if (!framePacingRefreshKnown(hz)) return 0.0f;
    return (float)(1000.0 / hz);
}

/* A bar's colour by its frame's time: the theme's ready, warning and error
   colours for a frame within 16.7 ms, within 33.3 ms and slower. */
static ImU32 barColour(float ms) {
    if (ms <= FG_MS_60 * FG_ROOM) return g_theme->statusReady;
    if (ms <= FG_MS_30 * FG_ROOM) return g_theme->statusHighPing;
    return g_theme->statusDisconnected;
}

static ImU32 withAlpha(ImU32 colour, float alpha) {
    ImVec4 c = ImGui::ColorConvertU32ToFloat4(colour);
    c.w *= alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
}

static float smallFont(void) {
    return SDL_floorf(ImGui::GetFontSize() * 0.8f);
}

/* How many frames a strip shows and how wide a bar is, for the room there
   is across. */
static void stripShape(float room, int *frames, float *barW) {
    float bw = ImGui::GetIO().DisplaySize.x >= 2400.0f ? 2.0f : 1.0f;
    int n = (int)(room / bw);
    if (n > FRAME_GRAPH_FRAMES) n = FRAME_GRAPH_FRAMES;
    if (n < 60) n = 60;
    *frames = n;
    *barW = bw;
}

static float stripHeight(void) {
    return SDL_floorf(ImGui::GetFontSize() * 3.2f);
}

/* One guide line across the strip at ms, with its label at the right end. */
static void guide(ImDrawList *dl, ImVec2 at, float w, float h, float scale,
                  float ms, const char *label, ImU32 colour) {
    if (ms <= 0.0f || ms > scale) return;
    float y = SDL_floorf(at.y + h - h * ms / scale) + 0.5f;
    dl->AddLine(ImVec2(at.x, y), ImVec2(at.x + w, y), colour, 1.0f,
                ImDrawFlags_StrokeLegacy);
    float size = smallFont();
    ImVec2 text = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, label);
    float ty = y - text.y - 1.0f;
    if (ty < at.y) ty = y + 1.0f;
    dl->AddText(ImGui::GetFont(), size, ImVec2(at.x + w - text.x - 2.0f, ty),
                colour, label);
}

/* The strip of g's newest frames at at, frames bars of barW across and h
   high, newest at the right. */
static void strip(ImDrawList *dl, ImVec2 at, int frames, float barW, float h,
                  const FrameGraph *g, const FrameGraphStats *stats,
                  float refreshMs) {
    float w = (float)frames * barW;
    /* The scale is for the usual frame, not the one slowest: a single long
       frame would flatten every other bar. A frame over half as long again
       as the average may reach the top and stop there, in the slow
       colour. */
    float tallest = stats->avgMs * 1.5f;
    if (tallest > stats->worstMs) tallest = stats->worstMs;
    float scale = frameGraphScaleMs(tallest, refreshMs);
    dl->AddRectFilled(at, ImVec2(at.x + w, at.y + h),
                      withAlpha(ImGui::GetColorU32(ImGuiCol_WindowBg), 0.80f));
    int count = frameGraphCount(g);
    int first = count > frames ? count - frames : 0;
    ImU32 waitColour = withAlpha(ImGui::GetColorU32(ImGuiCol_TextDisabled), 0.55f);
    float foot = at.y + h;
    for (int i = first; i < count; i++) {
        float ms = 0.0f, waitMs = 0.0f;
        frameGraphAt(g, i, &ms, &waitMs);
        float x = at.x + w - (float)(count - i) * barW;
        float full = h * (ms < scale ? ms : scale) / scale;
        float work = h * ((ms - waitMs) < scale ? (ms - waitMs) : scale) / scale;
        if (full < 1.0f) full = 1.0f;
        if (work > full) work = full;
        /* The time spent drawing from the foot up, in the frame's colour,
           and the time spent waiting dimmed over it. */
        if (work > 0.0f) {
            dl->AddRectFilled(ImVec2(x, foot - work), ImVec2(x + barW, foot),
                              barColour(ms));
        }
        if (full > work) {
            dl->AddRectFilled(ImVec2(x, foot - full),
                              ImVec2(x + barW, foot - work), waitColour);
        }
    }
    ImU32 line = withAlpha(ImGui::GetColorU32(ImGuiCol_Text), 0.45f);
    guide(dl, at, w, h, scale, FG_MS_60, "16.7", line);
    guide(dl, at, w, h, scale, FG_MS_30 - 0.1f, "33.3", line);
    /* The display's own interval, where it is neither of those. */
    if (refreshMs > 0.0f && SDL_fabsf(refreshMs - FG_MS_60) > 0.5f &&
        SDL_fabsf(refreshMs - 33.3f) > 0.5f) {
        char label[24];
        SDL_snprintf(label, sizeof(label), "%.0f Hz", 1000.0f / refreshMs);
        guide(dl, at, w, h, scale, refreshMs, label,
              withAlpha(g_theme->statusOnline, 0.80f));
    }
    dl->AddRect(at, ImVec2(at.x + w, at.y + h),
                ImGui::GetColorU32(ImGuiCol_Border));
}

/* The line under a strip: the last frame, the slowest and the 1% low. */
static const char *figures(FigureLine *line, const FrameGraphStats *stats) {
    Uint64 now = SDL_GetTicks();
    if (line->text[0] != '\0' && now - line->at < FG_FIGURES_MS) {
        return line->text;
    }
    line->at = now;
    MessageArgs args;
    SDL_zero(args);
    SDL_snprintf(args.string1, sizeof(args.string1), "%.1f", stats->lastMs);
    SDL_snprintf(args.string2, sizeof(args.string2), "%.1f", stats->worstMs);
    SDL_snprintf(args.string3, sizeof(args.string3), "%.0f", stats->lowFps);
    SDL_strlcpy(line->text, langGetTextFmt(STR_FRAMEGRAPH_FIGURES, &args),
                sizeof(line->text));
    return line->text;
}

/* The two parts of a bar named, each after a square of its colour, on the
   line at at. Returns the width taken. */
static float legend(ImDrawList *dl, ImVec2 at, bool draw) {
    float size = smallFont();
    ImFont *font = ImGui::GetFont();
    const char *names[2] = { langGetText(STR_FRAMEGRAPH_DRAWING),
                             langGetText(STR_FRAMEGRAPH_WAITING) };
    ImU32 colours[2] = { g_theme->statusReady,
                         withAlpha(ImGui::GetColorU32(ImGuiCol_TextDisabled),
                                   0.55f) };
    float x = at.x;
    for (int i = 0; i < 2; i++) {
        float box = SDL_floorf(size * 0.6f);
        if (draw) {
            float top = at.y + SDL_floorf((size - box) * 0.5f) + 1.0f;
            dl->AddRectFilled(ImVec2(x, top), ImVec2(x + box, top + box),
                              colours[i]);
            dl->AddText(font, size, ImVec2(x + box + 3.0f, at.y),
                        ImGui::GetColorU32(ImGuiCol_TextDisabled), names[i]);
        }
        x += box + 3.0f +
             font->CalcTextSizeA(size, FLT_MAX, 0.0f, names[i]).x + size * 0.7f;
    }
    return x - at.x;
}

/* A whole graph at at: the strip, then its figures and the legend. */
static void graph(ImDrawList *dl, ImVec2 at, int frames, float barW,
                  const FrameGraph *g, const FrameGraphStats *stats,
                  float refreshMs, FigureLine *line) {
    float h = stripHeight();
    float size = smallFont();
    strip(dl, at, frames, barW, h, g, stats, refreshMs);
    ImVec2 textAt(at.x, at.y + h + 2.0f);
    dl->AddText(ImGui::GetFont(), size, textAt,
                ImGui::GetColorU32(ImGuiCol_Text), figures(line, stats));
    legend(dl, ImVec2(at.x, textAt.y + size + 1.0f), true);
}

static float graphHeight(void) {
    return stripHeight() + 2.0f + (smallFont() + 1.0f) * 2.0f;
}

extern "C" void imguiFrameGraphOverlay(SDL_Window *window) {
    if (!frameGraphShown()) return;
    const FrameGraph *g = frameGraphGame();
    FrameGraphStats stats;
    if (!frameGraphStatsOf(g, &stats)) return;
    static FigureLine line;
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    float pad = SDL_floorf(ImGui::GetFontSize() * 0.4f);
    int frames = 0;
    float barW = 1.0f;
    stripShape(vp->WorkSize.x * 0.28f, &frames, &barW);
    float w = (float)frames * barW;
    ImVec2 at(SDL_floorf(vp->WorkPos.x + pad * 2.0f),
              SDL_floorf(vp->WorkPos.y + pad * 2.0f));
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(at.x - pad, at.y - pad),
                      ImVec2(at.x + w + pad, at.y + graphHeight() + pad),
                      withAlpha(ImGui::GetColorU32(ImGuiCol_WindowBg), 0.70f),
                      ImGui::GetStyle().WindowRounding);
    graph(dl, at, frames, barW, g, &stats, refreshMsOf(window), &line);
}

extern "C" void imguiFrameGraphItem(const FrameGraph *g, SDL_Window *window) {
    FrameGraphStats stats;
    if (!frameGraphStatsOf(g, &stats)) return;
    static FigureLine line;
    int frames = 0;
    float barW = 1.0f;
    stripShape(ImGui::GetIO().DisplaySize.x * 0.28f, &frames, &barW);
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2((float)frames * barW, graphHeight()));
    graph(ImGui::GetWindowDrawList(), at, frames, barW, g, &stats,
          refreshMsOf(window), &line);
}

extern "C" float imguiFrameGraphSparkWidth(int n) {
    return (float)(n > 0 ? n : 0) * 2.0f;
}

extern "C" void imguiFrameGraphSpark(const float *bars, int n, float worstMs,
                                     const char *tip) {
    float h = ImGui::GetTextLineHeight();
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(imguiFrameGraphSparkWidth(n), h));
    if (tip != nullptr && tip[0] != '\0' &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        ImGui::SetTooltip("%s", tip);
    }
    if (bars == nullptr || n <= 0) return;
    float scale = frameGraphScaleMs(worstMs, 0.0f);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float foot = at.y + h;
    for (int i = 0; i < n; i++) {
        float tall = h * (bars[i] < scale ? bars[i] : scale) / scale;
        if (tall < 1.0f) tall = 1.0f;
        float x = at.x + (float)i * 2.0f;
        dl->AddRectFilled(ImVec2(x, foot - tall), ImVec2(x + 2.0f, foot),
                          barColour(bars[i]));
    }
}
