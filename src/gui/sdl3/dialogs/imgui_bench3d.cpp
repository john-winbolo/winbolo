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
 * Name:          imgui_bench3d.cpp
 * Purpose:       See imgui_bench3d.h.
 *********************************************************/

#include "imgui_bench3d.h"
#include "imgui_autoq.h"
#if defined(WINBOLO_FRAME_GRAPH)
#include "imgui_frame_graph.h"
#endif

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "imgui_dialog_utils.h"
#include "imgui_settings_rows.h"
#include "dialog_quit.h"
#include "dialog_footer.h"
#include "../imgui_steam_nav.h"
#include "../sdl3draw.h"
#include "../bench3d.h"
#include "../bench3d_run.h"
#include "../map_preview_3d.h"
#include "../skin_source.h"
#include "../scene3d/scene3d_view.h"  /* SCENE3D_VIEW_QUALITY_* */
#include "../view3d_detail.h"         /* the Custom quality's values */
#include "imgui_settings.h"           /* the names of their levels */
#include "../../ui_mode.h"
#include "../../lang.h"
#include "../../../common/debug_switches.h"

/* The player's 3D quality (gamefront.h), the box ticked to begin with. */
extern "C" int gameFrontView3dQuality;
/* And the player's tank motion and camera shake, which a Custom run draws
   with as the game does. */
extern "C" bool gameFrontView3dTankMotion;
extern "C" bool gameFrontView3dShake;

/* The build's version, commit and date, as the About box shows them; the
   last two are given only to the files that print them (CMakeLists.txt). */
#ifndef WINBOLO_DISPLAY_VERSION
#define WINBOLO_DISPLAY_VERSION "?"
#endif
#ifndef WINBOLO_GIT_HASH
#define WINBOLO_GIT_HASH "?"
#endif
#ifndef WINBOLO_BUILD_DATE
#define WINBOLO_BUILD_DATE "?"
#endif

/* The fixed sizes a run can be drawn at, after the window's own. */
static const int kSizes[][2] = {
    { 1280, 800 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 },
};
#define BENCH_SIZES ((int)(sizeof(kSizes) / sizeof(kSizes[0])))
#define BENCH_RES   (1 + BENCH_SIZES)
/* The four levels, then Custom: the player's saved Custom values. */
#define BENCH_QUALITIES 5
#define BENCH_CUSTOM    VIEW3D_QUALITY_CUSTOM

static const langid kQualityNames[BENCH_QUALITIES] = {
    STR_BENCH3D_Q_LOW, STR_BENCH3D_Q_MEDIUM, STR_BENCH3D_Q_HIGH,
    STR_BENCH3D_Q_ULTRA, STR_DLG3D_Q_CUSTOM,
};

/* The window's state, kept while the dialog is open. */
static struct {
    bool                   started;   /* the ticks below have been set */
    bool                   res[BENCH_RES];
    std::vector<SkinEntry> skins;     /* after Default */
    std::vector<char>      skinTicked;  /* [0] Default, then skins */
    bool                   quality[BENCH_QUALITIES];
    int                    length;
    int                    source;    /* BENCH3D_SOURCE_* the runs are asked for */
    /* The results' header, made when the runs start. */
    std::string            gpu, os, build, scene, lengthText, date, stamp;
    /* The Custom values the runs drew with, when one did, listed under the
       results: each value's name and level. */
    bool                   customRun;
    std::string            customLabel[SCENE3D_DETAIL_CUSTOM];
    std::string            customValue[SCENE3D_DETAIL_CUSTOM];
    bool                   copied;
    bool                   saveFailed;
    std::string            savedPath;
} s_b;

/* The Benchmark window: up, or not (bench3d.h). */
static Bench3dPopup s_popup;
#define BENCH_POPUP_ID "###bench3dPopup"

/* The window's own drawing size, in pixels. */
static void windowSize(int *w, int *h) {
    *w = *h = 0;
    SDL_Renderer *renderer = sdl3DrawGetRenderer();
    if (renderer == nullptr ||
        !SDL_GetCurrentRenderOutputSize(renderer, w, h) || *w < 1 || *h < 1) {
        *w = 1024;
        *h = 768;
    }
}

/* Resolution i: 0 the window's, then the fixed ones. */
static void resSize(int i, int *w, int *h) {
    if (i == 0) {
        windowSize(w, h);
    } else {
        *w = kSizes[i - 1][0];
        *h = kSizes[i - 1][1];
    }
}

/* A fixed size the same as the window's is left out: the window's row is
   that size already. */
static bool resShown(int i) {
    if (i == 0) return true;
    int ww, wh;
    windowSize(&ww, &wh);
    return !(kSizes[i - 1][0] == ww && kSizes[i - 1][1] == wh);
}

/* One box ticked in each group, the player's own: the window's size, the
   chosen skin and the 3D quality. The skins are listed once a dialog. */
static void sectionStart(void) {
    if (s_b.started) return;
    s_b.started = true;
    for (int i = 0; i < BENCH_RES; i++) s_b.res[i] = i == 0;
    s_b.skins.clear();
    int found = skinScanCount();
    if (found > 0) {
        s_b.skins.resize((size_t)found);
        found = skinScan(s_b.skins.data(), found);
        s_b.skins.resize((size_t)(found > 0 ? found : 0));
    }
    s_b.skinTicked.assign(s_b.skins.size() + 1, 0);
    const char *chosen = skinGetRequested();
    if (chosen == nullptr) chosen = "";
    bool any = false;
    for (size_t i = 0; i < s_b.skins.size(); i++) {
        if (chosen[0] != '\0' && strcmp(s_b.skins[i].id, chosen) == 0 &&
            !s_b.skins[i].pending) {
            s_b.skinTicked[i + 1] = 1;
            any = true;
            break;
        }
    }
    if (!any) s_b.skinTicked[0] = 1;
    int q = gameFrontView3dQuality;
    if (q < 0) q = 0;
    if (q >= BENCH_QUALITIES) q = BENCH_QUALITIES - 1;
    for (int i = 0; i < BENCH_QUALITIES; i++) s_b.quality[i] = i == q;
    s_b.length = BENCH3D_QUICK;
    s_b.source = BENCH3D_SOURCE_RECORDING;
}

/* The runs the ticks ask for, in the order they go. */
static int planRuns(std::vector<Bench3dRun> &runs) {
    bool resTicked[BENCH_RES];
    for (int i = 0; i < BENCH_RES; i++) resTicked[i] = s_b.res[i] && resShown(i);
    std::unique_ptr<bool[]> skinTicked(new bool[s_b.skinTicked.size() + 1]);
    for (size_t i = 0; i < s_b.skinTicked.size(); i++) {
        skinTicked[i] = s_b.skinTicked[i] != 0 &&
                        (i == 0 || !s_b.skins[i - 1].pending);
    }
    int n = bench3dPlanRuns(resTicked, BENCH_RES, skinTicked.get(),
                            (int)s_b.skinTicked.size(), s_b.quality,
                            BENCH_QUALITIES, nullptr, 0);
    runs.resize((size_t)n);
    if (n > 0) {
        bench3dPlanRuns(resTicked, BENCH_RES, skinTicked.get(),
                        (int)s_b.skinTicked.size(), s_b.quality,
                        BENCH_QUALITIES, runs.data(), n);
    }
    return n;
}

/* One of the two things the runs can play, as the window names it. */
static const char *sourceName(int source) {
    return langGetText(source == BENCH3D_SOURCE_RECORDING
                           ? STR_BENCH3D_SRC_RECORDING : STR_BENCH3D_SRC_SCENE);
}

/* Why the recorded game was not played. */
static const char *recWhy(int why) {
    switch (why) {
        case BENCH3D_REC_MISSING: return langGetText(STR_BENCH3D_REC_WHY_MISSING);
        case BENCH3D_REC_BUSY:    return langGetText(STR_BENCH3D_REC_WHY_BUSY);
        default:                  return langGetText(STR_BENCH3D_REC_WHY_UNREADABLE);
    }
}

static const char *skinName(int i) {
    return i == 0 ? langGetText(STR_DLGSKIN_DEFAULT)
                  : s_b.skins[(size_t)i - 1].displayName;
}

/* The lines of the results' header, made as the runs start. */
static void makeHeader(void) {
    SDL_GPUDevice *device = sdl3DrawGetGpuDevice();
    std::string gpu = "?";
    if (device != nullptr) {
        SDL_PropertiesID props = SDL_GetGPUDeviceProperties(device);
        const char *name = SDL_GetStringProperty(props,
            SDL_PROP_GPU_DEVICE_NAME_STRING, nullptr);
        const char *driver = SDL_GetStringProperty(props,
            SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, nullptr);
        const char *version = SDL_GetStringProperty(props,
            SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, nullptr);
        const char *backend = SDL_GetGPUDeviceDriver(device);
        gpu = name != nullptr ? name : "?";
        gpu += " (";
        gpu += backend != nullptr ? backend : "?";
        if (driver != nullptr) {
            gpu += ", ";
            gpu += driver;
        }
        if (version != nullptr) {
            gpu += " ";
            gpu += version;
        }
        gpu += ")";
    }
    s_b.gpu = gpu;
    s_b.os = SDL_GetPlatform();
    if (uiModeIsSteamDeck()) s_b.os += " (Steam Deck)";
    s_b.build = "WinBolo v" WINBOLO_DISPLAY_VERSION " \xC2\xB7 "
                WINBOLO_GIT_HASH " \xC2\xB7 " WINBOLO_BUILD_DATE;
    /* What the runs play, which they know once they have started. */
    Bench3dRunPlayed played;
    bench3dRunPlayed(&played);
    MessageArgs args;
    SDL_zero(args);
    if (played.source == BENCH3D_SOURCE_RECORDING) {
        SDL_strlcpy(args.string1,
                    played.name[0] != '\0' ? played.name
                                           : langGetText(STR_BENCH3D_REC_UNNAMED),
                    sizeof(args.string1));
        SDL_snprintf(args.string2, sizeof(args.string2), "%g",
                     (double)played.span.fromMs / 1000.0);
        SDL_snprintf(args.string3, sizeof(args.string3), "%g",
                     (double)played.span.toMs / 1000.0);
        s_b.scene = langGetTextFmt(STR_BENCH3D_REC_SCENE, &args);
    } else if (played.asked == BENCH3D_SOURCE_RECORDING) {
        SDL_strlcpy(args.string1, BENCH3D_SCENE_NAME, sizeof(args.string1));
        SDL_strlcpy(args.string2, recWhy(played.why), sizeof(args.string2));
        s_b.scene = langGetTextFmt(STR_BENCH3D_FALLBACK_SCENE, &args);
    } else {
        SDL_strlcpy(args.string1, BENCH3D_SCENE_NAME, sizeof(args.string1));
        s_b.scene = langGetTextFmt(STR_BENCH3D_STATIC_SCENE, &args);
    }
    SDL_zero(args);
    SDL_strlcpy(args.string1,
                langGetText(s_b.length == BENCH3D_FULL ? STR_BENCH3D_FULL
                                                       : STR_BENCH3D_QUICK),
                sizeof(args.string1));
    if (played.source == BENCH3D_SOURCE_RECORDING &&
        bench3dSpanRealTime(&played.span)) {
        /* At the game's own speed a run is seconds of the game, as the fixed
           scene's is seconds. */
        SDL_snprintf(args.string2, sizeof(args.string2), "%g",
                     (double)(played.span.fromMs - played.span.seekMs) / 1000.0);
        args.number = (int)((played.span.toMs - played.span.fromMs + 500u) / 1000u);
        s_b.lengthText = langGetTextFmt(STR_BENCH3D_LENGTH_TEXT, &args);
    } else if (played.source == BENCH3D_SOURCE_RECORDING) {
        /* At a fixed number of ticks a frame a run is a number of frames. */
        args.number = played.span.warmupFrames;
        args.number2 = played.span.measureFrames;
        args.number3 = played.span.stepTicks * BENCH3D_TICK_MS;
        s_b.lengthText = langGetTextFmt(STR_BENCH3D_REC_LENGTH_TEXT, &args);
    } else {
        /* Quick's warm-up is a second and a half, so it is given as text. */
        SDL_snprintf(args.string2, sizeof(args.string2), "%g",
                     (double)bench3dWarmupSeconds(s_b.length));
        args.number = (int)bench3dMeasureSeconds(s_b.length);
        s_b.lengthText = langGetTextFmt(STR_BENCH3D_LENGTH_TEXT, &args);
    }

    SDL_Time now = 0;
    SDL_DateTime dt;
    SDL_zero(dt);
    if (SDL_GetCurrentTime(&now)) SDL_TimeToDateTime(now, &dt, true);
    char buf[64];
    SDL_snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d", dt.year,
                 dt.month, dt.day, dt.hour, dt.minute);
    s_b.date = buf;
    SDL_snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d", dt.year,
                 dt.month, dt.day, dt.hour, dt.minute, dt.second);
    s_b.stamp = buf;
}

static void fillHeader(Bench3dHeader *h) {
    SDL_zero(*h);
    h->title = langGetText(STR_BENCH3D_TITLE);
    h->label[0] = langGetText(STR_BENCH3D_H_GPU);   h->value[0] = s_b.gpu.c_str();
    h->label[1] = langGetText(STR_BENCH3D_H_OS);    h->value[1] = s_b.os.c_str();
    h->label[2] = langGetText(STR_BENCH3D_H_BUILD); h->value[2] = s_b.build.c_str();
    h->label[3] = langGetText(STR_BENCH3D_H_SCENE); h->value[3] = s_b.scene.c_str();
    h->label[4] = langGetText(STR_BENCH3D_H_LENGTH); h->value[4] = s_b.lengthText.c_str();
    h->label[5] = langGetText(STR_BENCH3D_H_DATE);  h->value[5] = s_b.date.c_str();
    h->count = 6;
    if (s_b.customRun) {
        h->notesTitle = langGetText(STR_BENCH3D_CUSTOM_VALUES);
        for (int i = 0; i < SCENE3D_DETAIL_CUSTOM && i < BENCH3D_NOTES_MAX; i++) {
            h->noteLabel[i] = s_b.customLabel[i].c_str();
            h->noteValue[i] = s_b.customValue[i].c_str();
        }
        h->noteCount = SCENE3D_DETAIL_CUSTOM;
    }
}

/* The Custom values in words, for the results: each value's name, and its
   level as the Settings dialog names it. */
static void noteCustom(const Scene3dDetail *detail) {
    static const langid labels[SCENE3D_DETAIL_CUSTOM] = {
        STR_DLG3D_D_AA, STR_DLG3D_D_POST, STR_DLG3D_D_SHADOWS,
        STR_DLG3D_D_BLOOM, STR_DLG3D_D_CORNERS, STR_DLG3D_D_TREES,
        STR_DLG3D_D_WATER, STR_DLG3D_D_LIGHTING, STR_DLG3D_D_EFFECTS,
        STR_DLG3D_D_PILL_SMOKE, STR_DLG3D_D_AMBIENT,
    };
    for (int i = 0; i < SCENE3D_DETAIL_CUSTOM; i++) {
        s_b.customLabel[i] = langGetText(labels[i]);
        const char *names[8];
        int n = imguiSettings3dDetailLevelNames(i, names);
        int level = scene3dDetailLevel(detail, i);
        s_b.customValue[i] = level >= 0 && level < n ? names[level] : "?";
    }
}

static void fillColumns(const char *cols[BENCH3D_COLS]) {
    cols[BENCH3D_COL_RES]       = langGetText(STR_BENCH3D_RESOLUTION);
    cols[BENCH3D_COL_SKIN]      = langGetText(STR_BENCH3D_SKIN);
    cols[BENCH3D_COL_QUALITY]   = langGetText(STR_BENCH3D_QUALITY);
    cols[BENCH3D_COL_AVG]       = langGetText(STR_BENCH3D_COL_AVG);
    cols[BENCH3D_COL_MIN]       = langGetText(STR_BENCH3D_COL_MIN);
    cols[BENCH3D_COL_MAX]       = langGetText(STR_BENCH3D_COL_MAX);
    cols[BENCH3D_COL_LOW]       = langGetText(STR_BENCH3D_COL_LOW);
    cols[BENCH3D_COL_MEDIAN]    = langGetText(STR_BENCH3D_COL_MEDIAN);
    cols[BENCH3D_COL_CPU]       = langGetText(STR_BENCH3D_COL_CPU);
    cols[BENCH3D_COL_WAIT]      = langGetText(STR_BENCH3D_COL_WAIT);
    cols[BENCH3D_COL_TRIANGLES] = langGetText(STR_BENCH3D_COL_TRIANGLES);
    cols[BENCH3D_COL_DRAWS]     = langGetText(STR_BENCH3D_COL_DRAWS);
    cols[BENCH3D_COL_READY]     = langGetText(STR_BENCH3D_COL_READY);
    cols[BENCH3D_COL_VRAM]      = langGetText(STR_BENCH3D_COL_VRAM);
}

/* The results as Markdown (csv false) or CSV. */
static std::string resultsText(bool csv) {
    Bench3dHeader h;
    fillHeader(&h);
    const char *cols[BENCH3D_COLS];
    fillColumns(cols);
    int count = 0;
    const Bench3dResult *rows = bench3dRunResults(&count);
    size_t need = csv ? bench3dFormatCsv(&h, cols,
                                         langGetText(STR_BENCH3D_COL_ERROR),
                                         rows, count, nullptr, 0)
                      : bench3dFormatMarkdown(&h, cols, rows, count, nullptr, 0);
    std::string text(need + 1, '\0');
    if (csv) {
        bench3dFormatCsv(&h, cols, langGetText(STR_BENCH3D_COL_ERROR), rows,
                         count, &text[0], text.size());
    } else {
        bench3dFormatMarkdown(&h, cols, rows, count, &text[0], text.size());
    }
    text.resize(need);
    return text;
}

/* Writes both files into the "benchmarks" folder beside the game's other
   files (the clips folder's), and keeps the path to show. */
static void saveResults(void) {
    s_b.saveFailed = true;
    s_b.savedPath.clear();
    char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
    if (prefDir == nullptr) return;
    std::string dir = std::string(prefDir) + "benchmarks";
    SDL_free(prefDir);
    if (!SDL_CreateDirectory(dir.c_str())) return;
    std::string stem = dir + "/benchmark-" + s_b.stamp;
    std::string md = resultsText(false);
    std::string csv = resultsText(true);
    if (!SDL_SaveFile((stem + ".md").c_str(), md.data(), md.size())) return;
    if (!SDL_SaveFile((stem + ".csv").c_str(), csv.data(), csv.size())) return;
    s_b.saveFailed = false;
    s_b.savedPath = stem + ".md";
    s_b.savedPath += "\n" + stem + ".csv";
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "3D benchmark: saved %s.md and .csv",
                stem.c_str());
}

/* Starts the runs the ticks ask for. */
static void startRuns(const std::vector<Bench3dRun> &plan) {
    std::vector<Bench3dRunSpec> specs(plan.size());
    /* Custom's saved values, made from the showing level if there are none
       yet, with the player's tank motion and camera shake. */
    Scene3dDetail custom;
    {
        View3dQuality q;
        gameFrontView3dQualityGet(&q);
        view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
        view3dQualityInEffect(&q, gameFrontView3dTankMotion,
                              gameFrontView3dShake, &custom);
    }
    for (size_t i = 0; i < plan.size(); i++) {
        Bench3dRunSpec &s = specs[i];
        SDL_zero(s);
        resSize(plan[i].res, &s.width, &s.height);
        if (plan[i].skin > 0) {
            SDL_strlcpy(s.skinId, s_b.skins[(size_t)plan[i].skin - 1].id,
                        sizeof(s.skinId));
        }
        SDL_strlcpy(s.skinName, skinName(plan[i].skin), sizeof(s.skinName));
        if (plan[i].quality == BENCH_CUSTOM) {
            /* The saved Custom values, drawn in place of high's. */
            s.quality = SCENE3D_VIEW_QUALITY_HIGH;
            s.detailOn = true;
            s.detail = custom;
        } else {
            s.quality = SCENE3D_VIEW_QUALITY_LOW + plan[i].quality;
        }
        SDL_strlcpy(s.qualityName, langGetText(kQualityNames[plan[i].quality]),
                    sizeof(s.qualityName));
    }
    s_b.customRun = false;
    for (size_t i = 0; i < plan.size(); i++) {
        if (plan[i].quality == BENCH_CUSTOM) s_b.customRun = true;
    }
    if (s_b.customRun) noteCustom(&custom);
    static Bench3dRunTexts texts;
    texts.stopped   = langGetText(STR_BENCH3D_ERR_STOPPED);
    texts.noSkin    = langGetText(STR_BENCH3D_ERR_SKIN);
    texts.noMap     = langGetText(STR_BENCH3D_ERR_MAP);
    texts.noView    = langGetText(STR_BENCH3D_ERR_VIEW);
    texts.notReady  = langGetText(STR_BENCH3D_ERR_NOT_READY);
    texts.noPicture = langGetText(STR_BENCH3D_ERR_NO_PICTURE);
    s_b.copied = false;
    s_b.saveFailed = false;
    s_b.savedPath.clear();
    bench3dRunSetSource(s_b.source);
    bench3dRunStart(sdl3DrawGetRenderer(), specs.data(), (int)specs.size(),
                    s_b.length, &texts);
    /* After the start: the header says what the runs do play. */
    makeHeader();
}

/* A tooltip wrapped to a readable width. */
static void sectionTooltip(const char *text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    if (ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

/* The three groups of tick boxes, side by side. */
static void sectionChoices(void) {
    if (!ImGui::BeginTable("##bench3dChoices", 3,
                           ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn(langGetText(STR_BENCH3D_RESOLUTION),
                            ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(langGetText(STR_BENCH3D_SKIN),
                            ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn(langGetText(STR_BENCH3D_QUALITY),
                            ImGuiTableColumnFlags_WidthStretch, 0.8f);
    ImGui::TableHeadersRow();
    ImGui::TableNextRow();

    ImGui::TableSetColumnIndex(0);
    for (int i = 0; i < BENCH_RES; i++) {
        if (!resShown(i)) continue;
        int w, h;
        resSize(i, &w, &h);
        char label[96];
        if (i == 0) {
            MessageArgs args;
            SDL_zero(args);
            SDL_snprintf(args.string1, sizeof(args.string1), "%dx%d", w, h);
            SDL_snprintf(label, sizeof(label), "%s##bench3dRes%d",
                         langGetTextFmt(STR_BENCH3D_RES_WINDOW, &args), i);
        } else {
            SDL_snprintf(label, sizeof(label), "%dx%d##bench3dRes%d", w, h, i);
        }
        ImGui::Checkbox(label, &s_b.res[i]);
    }

    ImGui::TableSetColumnIndex(1);
    for (size_t i = 0; i < s_b.skinTicked.size(); i++) {
        /* A skin still downloading is listed but cannot be ticked yet. */
        bool pending = i > 0 && s_b.skins[i - 1].pending;
        bool ticked = s_b.skinTicked[i] != 0 && !pending;
        ImGui::PushID((int)i);
        ImGui::BeginDisabled(pending);
        char label[SKIN_NAME_MAX + 16];
        SDL_snprintf(label, sizeof(label), "%s##bench3dSkin", skinName((int)i));
        if (ImGui::Checkbox(label, &ticked)) s_b.skinTicked[i] = ticked ? 1 : 0;
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    ImGui::TableSetColumnIndex(2);
    for (int i = 0; i < BENCH_QUALITIES; i++) {
        char label[64];
        SDL_snprintf(label, sizeof(label), "%s##bench3dQ%d",
                     langGetText(kQualityNames[i]), i);
        ImGui::Checkbox(label, &s_b.quality[i]);
        if (i == BENCH_CUSTOM) {
            sectionTooltip(langGetText(STR_BENCH3D_Q_CUSTOM_TIP));
        }
    }
    ImGui::EndTable();
}

/* The results' header and table (Copy and Save are under the window's
   body, popupResultButtons). */
static void sectionResults(void) {
    int count = 0;
    const Bench3dResult *rows = bench3dRunResults(&count);
    if (count <= 0) return;
    ImGui::Spacing();
    if (bench3dRunWasStopped()) {
        MessageArgs args;
        SDL_zero(args);
        int done = 0;
        for (int i = 0; i < count; i++) done += rows[i].ok ? 1 : 0;
        args.number = done;
        args.number2 = bench3dRunAsked();
        ImGui::TextDisabled("%s", langGetTextFmt(STR_BENCH3D_STOPPED_NOTE, &args));
    }
    /* Runs asked for the recorded game that drew the fixed scene. */
    Bench3dRunPlayed played;
    bench3dRunPlayed(&played);
    if (played.asked == BENCH3D_SOURCE_RECORDING &&
        played.source != BENCH3D_SOURCE_RECORDING) {
        MessageArgs args;
        SDL_zero(args);
        SDL_strlcpy(args.string1, recWhy(played.why), sizeof(args.string1));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(langGetTextFmt(STR_BENCH3D_FALLBACK_NOTE, &args));
        ImGui::PopTextWrapPos();
    }
    /* The last run with figures, in one line over the rest, and what it
       played: only a run of what these runs played is given here. */
    int last = bench3dLastFinishedOf(rows, count, played.source);
    if (last >= 0) {
        MessageArgs args;
        SDL_zero(args);
        args.number = rows[last].width;
        args.number2 = rows[last].height;
        bench3dCell(&rows[last], BENCH3D_COL_AVG, args.string1, sizeof(args.string1));
        bench3dCell(&rows[last], BENCH3D_COL_MIN, args.string2, sizeof(args.string2));
        bench3dCell(&rows[last], BENCH3D_COL_MAX, args.string3, sizeof(args.string3));
        ImGui::TextUnformatted(langGetTextFmt(STR_BENCH3D_LAST_RUN, &args));
        SDL_zero(args);
        SDL_strlcpy(args.string1, sourceName(rows[last].source),
                    sizeof(args.string1));
        ImGui::SameLine();
        ImGui::TextDisabled("%s", langGetTextFmt(STR_BENCH3D_LAST_RUN_PLAYED, &args));
    }
    Bench3dHeader h;
    fillHeader(&h);
    ImGui::PushTextWrapPos(0.0f);
    for (int i = 0; i < h.count; i++) {
        ImGui::TextDisabled("%s: %s", h.label[i], h.value[i]);
    }
    ImGui::PopTextWrapPos();

    const char *cols[BENCH3D_COLS];
    fillColumns(cols);
    float rowsH = ImGui::GetTextLineHeightWithSpacing() * (float)(count + 1) +
                  ImGui::GetStyle().ScrollbarSize + 8.0f;
    /* Before the figures, where the graph is built in, each run's frames as
       a small graph, so it is in sight without scrolling across: a column
       of the window alone, not of the copied or saved text. */
#if defined(WINBOLO_FRAME_GRAPH)
    const int sparkCols = 1;
#else
    const int sparkCols = 0;
#endif
    if (ImGui::BeginTable("##bench3dResults", BENCH3D_COLS + sparkCols,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                          ImGuiTableFlags_SizingFixedFit |
                          ImGuiTableFlags_ScrollX,
                          ImVec2(0.0f, rowsH))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        for (int c = 0; c < BENCH3D_COLS; c++) {
#if defined(WINBOLO_FRAME_GRAPH)
            if (c == BENCH3D_COL_AVG) {
                ImGui::TableSetupColumn(langGetText(STR_FRAMEGRAPH_COLUMN));
            }
#endif
            ImGui::TableSetupColumn(cols[c]);
        }
        ImGui::TableHeadersRow();
        for (int r = 0; r < count; r++) {
            ImGui::TableNextRow();
#if defined(WINBOLO_FRAME_GRAPH)
            {
                const float *bars = nullptr;
                float worstMs = 0.0f;
                ImGui::TableSetColumnIndex(BENCH3D_COL_AVG);
                if (bench3dRunSpark(r, &bars, &worstMs)) {
                    MessageArgs tip;
                    SDL_zero(tip);
                    SDL_snprintf(tip.string1, sizeof(tip.string1), "%.1f", worstMs);
                    imguiFrameGraphSpark(
                        bars, BENCH3D_SPARK_BARS, worstMs,
                        langGetTextFmt(STR_FRAMEGRAPH_COLUMN_TIP, &tip));
                } else {
                    ImGui::Dummy(ImVec2(
                        imguiFrameGraphSparkWidth(BENCH3D_SPARK_BARS), 1.0f));
                }
            }
#endif
            for (int c = 0; c < BENCH3D_COLS; c++) {
                ImGui::TableSetColumnIndex(
                    c >= BENCH3D_COL_AVG ? c + sparkCols : c);
                if (!rows[r].ok && c == BENCH3D_COL_AVG) {
                    ImGui::TextUnformatted(rows[r].error);
                    continue;
                }
                char cell[BENCH3D_TEXT * 2];
                bench3dCell(&rows[r], c, cell, sizeof(cell));
                if (c >= BENCH3D_COL_AVG) {
                    /* Figures to the right of their column. */
                    float w = ImGui::CalcTextSize(cell).x;
                    float room = ImGui::GetContentRegionAvail().x;
                    if (room > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - w);
                }
                ImGui::TextUnformatted(cell);
            }
        }
        ImGui::EndTable();
    }
    sectionTooltip(langGetText(STR_BENCH3D_TABLE_TIP));
}

/* Why runs cannot be made here, if they cannot: in a game (the in-game
   overlay draws the same tab), or with no 3D view now. Null when they can. */
static const char *whyNoRuns(const SettingsRenderCtx *ctx) {
    int view = sdl3DrawScene3dWhyNot();
    if (ctx != nullptr && ctx->inGame) {
        return langGetText(STR_BENCH3D_WHY_IN_GAME);
    }
    /* The lobby has to go on drawing and answering its server. */
    if (ctx != nullptr && ctx->inLobby) {
        return langGetText(STR_BENCH3D_WHY_IN_LOBBY);
    }
    if (view == SDL3DRAW_SCENE3D_NEXT_START) {
        return langGetText(STR_BENCH3D_WHY_RESTART);
    }
    if (view != SDL3DRAW_SCENE3D_OK || !mapPreview3dCanDraw()) {
        return langGetText(STR_BENCH3D_WHY_NO_3D);
    }
    return nullptr;
}

/* WINBOLO_DEBUG_BENCH3D, for machines with nobody at them: presses the
   Benchmark button (which 0) and then Run (which 1), each once, two seconds
   after the button is first on the screen. */
static bool debugPress(int which) {
    static const char *on = nullptr;
    static bool read = false, done[2] = { false, false };
    static Uint64 since[2] = { 0, 0 };
    if (!read) {
        read = true;
        on = debugSwitchGet("WINBOLO_DEBUG_BENCH3D");
    }
    if (on == nullptr || done[which]) return false;
    if (since[which] == 0) since[which] = SDL_GetTicks();
    if (SDL_GetTicks() - since[which] < 2000) return false;
    done[which] = true;
    return true;
}

extern "C" void imguiBench3dSection(SettingsRenderCtx *ctx) {
    settingsRowHeading(langGetText(STR_BENCH3D_HEADING));
    const char *why = whyNoRuns(ctx);
    /* The button sits in the control column with what it does as its
       tooltip; why it cannot be pressed stays on the page, under it. */
    settingsRowValueOnly();
    ImGui::BeginDisabled(why != nullptr);
    if (ImGui::Button(langGetText(STR_BENCH3D_OPEN)) ||
        (why == nullptr && debugPress(0))) {
        bench3dPopupAsk(&s_popup);
    }
    ImGui::EndDisabled();
    imguiHandOnHover();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled |
                             ImGuiHoveredFlags_ForTooltip)) {
        ImGui::SetTooltip("%s", langGetText(STR_BENCH3D_OPEN_NOTE));
    }
    if (why != nullptr) settingsRowNote(why);
}

/* Everything above the results: what it does, the tick boxes, the length,
   how many runs and how long, and Run. Returns true when Run was pressed
   and the runs have started. */
static bool popupChoices(const SettingsRenderCtx *ctx) {
    {
        MessageArgs args;
        SDL_zero(args);
        SDL_strlcpy(args.string1, BENCH3D_SCENE_NAME, sizeof(args.string1));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", s_b.source == BENCH3D_SOURCE_RECORDING
                                      ? langGetText(STR_BENCH3D_INTRO_REC)
                                      : langGetTextFmt(STR_BENCH3D_INTRO, &args));
        ImGui::PopTextWrapPos();
        /* What the runs play: the recorded game, or the scenery alone. */
        if (ImGui::RadioButton(langGetText(STR_BENCH3D_SRC_RECORDING),
                               s_b.source == BENCH3D_SOURCE_RECORDING)) {
            s_b.source = BENCH3D_SOURCE_RECORDING;
        }
        sectionTooltip(langGetText(STR_BENCH3D_SRC_RECORDING_TIP));
        ImGui::SameLine();
        if (ImGui::RadioButton(langGetText(STR_BENCH3D_SRC_SCENE),
                               s_b.source == BENCH3D_SOURCE_SCENE)) {
            s_b.source = BENCH3D_SOURCE_SCENE;
        }
        sectionTooltip(langGetTextFmt(STR_BENCH3D_SRC_SCENE_TIP, &args));
    }
    /* The automatic quality check's last outcome, when there is one. */
    imguiAutoQualityLastLine();
    sectionChoices();

    if (ImGui::RadioButton(langGetText(STR_BENCH3D_QUICK), s_b.length == BENCH3D_QUICK)) {
        s_b.length = BENCH3D_QUICK;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton(langGetText(STR_BENCH3D_FULL), s_b.length == BENCH3D_FULL)) {
        s_b.length = BENCH3D_FULL;
    }

    std::vector<Bench3dRun> plan;
    int runs = planRuns(plan);
    if (runs > 0) {
        MessageArgs args;
        SDL_zero(args);
        int minutes = bench3dRunPlanMinutes(runs, s_b.length, s_b.source);
        args.number = minutes;
        SDL_strlcpy(args.string1,
                    minutes == 1 ? langGetText(STR_BENCH3D_MINUTE_ONE)
                                 : langGetTextFmt(STR_BENCH3D_MINUTES, &args),
                    sizeof(args.string1));
        args.number = runs;
        ImGui::TextUnformatted(langGetTextFmt(
            runs == 1 ? STR_BENCH3D_COUNT_ONE : STR_BENCH3D_COUNT_MANY, &args));
    }

    /* Why Run cannot be pressed, if it cannot. */
    const char *why = whyNoRuns(ctx);
    MessageArgs whyArgs;
    SDL_zero(whyArgs);
    if (why == nullptr && runs == 0) {
        why = langGetText(STR_BENCH3D_WHY_NOTHING);
    } else if (why == nullptr && runs > BENCH3D_RUNS_MAX) {
        whyArgs.number = BENCH3D_RUNS_MAX;
        why = langGetTextFmt(STR_BENCH3D_WHY_TOO_MANY, &whyArgs);
    }
    bool started = false;
    ImGui::BeginDisabled(why != nullptr);
    if (ImGui::Button(langGetText(STR_BENCH3D_RUN), ImVec2(dialogFontW(120.0f), 0)) ||
        (why == nullptr && debugPress(1))) {
        startRuns(plan);
        started = true;
    }
    ImGui::EndDisabled();
    imguiHandOnHover();
    if (why != nullptr) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", why);
    }
    return started;
}

/* The width the results' table takes with every column at its widest,
   headers included, so the window can be made that wide. */
static float resultsTableWidth(void) {
    int count = 0;
    const Bench3dResult *rows = bench3dRunResults(&count);
    const char *cols[BENCH3D_COLS];
    fillColumns(cols);
    const ImGuiStyle &style = ImGui::GetStyle();
    float total = 0.0f;
    for (int c = 0; c < BENCH3D_COLS; c++) {
        float w = ImGui::CalcTextSize(cols[c]).x;
        for (int r = 0; r < count; r++) {
            char cell[BENCH3D_TEXT * 2];
            if (!rows[r].ok && c == BENCH3D_COL_AVG) {
                SDL_strlcpy(cell, rows[r].error, sizeof(cell));
            } else {
                bench3dCell(&rows[r], c, cell, sizeof(cell));
            }
            float cw = ImGui::CalcTextSize(cell).x;
            if (cw > w) w = cw;
        }
        total += w + style.CellPadding.x * 2.0f + 1.0f;
    }
#if defined(WINBOLO_FRAME_GRAPH)
    {
        float w = ImGui::CalcTextSize(langGetText(STR_FRAMEGRAPH_COLUMN)).x;
        float sw = imguiFrameGraphSparkWidth(BENCH3D_SPARK_BARS);
        total += (sw > w ? sw : w) + style.CellPadding.x * 2.0f + 1.0f;
    }
#endif
    return total + 1.0f;
}

/* Copy and Save, and what came of them, under the window's body where they
   are always in sight; and the height they take, for the body to leave. */
static float popupResultButtonsHeight(void) {
    int count = 0;
    bench3dRunResults(&count);
    if (count <= 0) return 0.0f;
    float h = ImGui::GetFrameHeightWithSpacing();
    if (s_b.saveFailed) {
        h += ImGui::GetTextLineHeightWithSpacing();
    } else if (!s_b.savedPath.empty()) {
        /* "Saved to:", then the two paths wrapped to the window's width. */
        float width = ImGui::GetContentRegionAvail().x;
        h += ImGui::GetTextLineHeightWithSpacing() +
             ImGui::CalcTextSize(s_b.savedPath.c_str(), nullptr, false, width).y +
             ImGui::GetStyle().ItemSpacing.y;
    }
    return h;
}

static void popupResultButtons(void) {
    int count = 0;
    bench3dRunResults(&count);
    if (count <= 0) return;
    if (ImGui::Button(langGetText(STR_BENCH3D_COPY), ImVec2(dialogFontW(100.0f), 0))) {
        std::string text = resultsText(false);
        s_b.copied = SDL_SetClipboardText(text.c_str());
    }
    imguiHandOnHover();
    ImGui::SameLine();
    if (ImGui::Button(langGetText(STR_BENCH3D_SAVE), ImVec2(dialogFontW(100.0f), 0))) {
        s_b.copied = false;
        saveResults();
    }
    imguiHandOnHover();
    if (s_b.copied) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", langGetText(STR_BENCH3D_COPIED));
    }
    if (s_b.saveFailed) {
        ImGui::TextUnformatted(langGetText(STR_BENCH3D_SAVE_FAILED));
    } else if (!s_b.savedPath.empty()) {
        /* Wrapped, as the height above reckons them. */
        ImGui::TextUnformatted(langGetText(STR_BENCH3D_SAVED));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", s_b.savedPath.c_str());
        ImGui::PopTextWrapPos();
    }
}

extern "C" void imguiBench3dPopup(SettingsRenderCtx *ctx) {
    if (!bench3dPopupIsUp(&s_popup)) return;
    char title[160];
    SDL_snprintf(title, sizeof(title), "%s" BENCH_POPUP_ID,
                 langGetText(STR_BENCH3D_TITLE));
    if (bench3dPopupWantsOpen(&s_popup)) {
        sectionStart();
        if (!ImGui::IsPopupOpen(BENCH_POPUP_ID)) ImGui::OpenPopup(title);
    }

    /* As wide as the results' table with no sideways scroll, where the
       screen has the room; as tall as most of the screen, the body scrolling
       inside it when there is more. */
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    const ImGuiStyle &style = ImGui::GetStyle();
    float w = resultsTableWidth() + style.WindowPadding.x * 2.0f +
              style.ScrollbarSize + style.ItemSpacing.x;
    float least = ImGui::GetFontSize() * 40.0f;
    if (w < least) w = least;
    if (w > vp->Size.x * 0.95f) w = vp->Size.x * 0.95f;
    float h = vp->Size.y * 0.9f;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f,
                                   vp->Pos.y + vp->Size.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);

    bool keepOpen = true;
    bool drawn = false;
    bool closeAsked = false;
    bool started = false;
    if (ImGui::BeginPopupModal(title, &keepOpen,
                               ImGuiWindowFlags_NoResize |
                               ImGuiWindowFlags_NoMove |
                               ImGuiWindowFlags_NoSavedSettings)) {
        drawn = true;
        /* The Close row the Settings window has, with Copy and Save and the
           saved files' paths above it, kept in sight under the body. */
        float footerH = ImGui::GetFrameHeightWithSpacing() +
                        style.ItemSpacing.y * 3.0f + 4.0f +
                        popupResultButtonsHeight();
        ImGui::BeginChild("##bench3dBody", ImVec2(0.0f, -footerH),
                          ImGuiChildFlags_NavFlattened);
        started = popupChoices(ctx);
        sectionResults();
        ImGui::EndChild();
        popupResultButtons();
        if (WBUI::DialogFooter(nullptr, langGetText(STR_CLOSE)) != WBUI::FOOTER_NONE) {
            closeAsked = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            closeAsked = true;
        }
        if (closeAsked) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (bench3dPopupStep(&s_popup, drawn, closeAsked)) {
        /* Closed, by its buttons or some other way: nothing is left going.
           Runs cannot be going while it is drawn, but a box opened in its
           place on the frame Run was pressed would leave them so; they are
           stopped as Escape stops them, which puts everything back. */
        if (bench3dRunActive()) bench3dRunStop();
        return;
    }
    if (started) bench3dPopupRunStarted(&s_popup);
}

extern "C" bool imguiBench3dRunning(void) {
    if (bench3dRunActive()) return true;
    /* The automatic quality check goes from one level's run to the next
       here, so the window stays with its runs between them. */
    return imguiAutoQualityActive() && imguiAutoQualityAdvance();
}

/* The line over the runs: which run, what it is and how long it has left,
   and how to stop. */
static void runOverlay(SDL_Window *window) {
    (void)window;
    Bench3dRunStatus status;
    if (!bench3dRunStatus(&status)) return;
    MessageArgs args;
    SDL_zero(args);
    char left[LANG_MSGARG_STRING_LEN];
    if (status.ready) {
        MessageArgs secs;
        SDL_zero(secs);
        secs.number = (int)SDL_ceilf(status.secondsLeft);
        SDL_strlcpy(left, langGetTextFmt(STR_BENCH3D_SECONDS_LEFT, &secs),
                    sizeof(left));
    } else {
        SDL_strlcpy(left, langGetText(STR_BENCH3D_GETTING_READY), sizeof(left));
    }
    args.number = status.index + 1;
    args.number2 = status.count;
    args.number3 = status.spec->width;
    args.number4 = status.spec->height;
    SDL_strlcpy(args.string1, status.spec->skinName, sizeof(args.string1));
    SDL_strlcpy(args.string2, status.spec->qualityName, sizeof(args.string2));
    SDL_strlcpy(args.string3, left, sizeof(args.string3));
    float pad = ImGui::GetFontSize() * 0.6f;
    ImGui::SetNextWindowPos(ImVec2(pad, pad));
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("##bench3dOverlay", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                 ImGuiWindowFlags_AlwaysAutoResize |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoFocusOnAppearing |
                 ImGuiWindowFlags_NoNav);
    if (imguiAutoQualityActive()) {
        /* A level's run of the automatic quality check. */
        imguiAutoQualityRunLines();
    } else {
        ImGui::TextUnformatted(langGetTextFmt(STR_BENCH3D_RUN_LINE, &args));
        ImGui::TextDisabled("%s", langGetText(STR_BENCH3D_STOP_HINT));
    }
#if defined(WINBOLO_FRAME_GRAPH)
    /* The run's frames as they come, warm-up included. A benchmark's run
       always has the graph; the quality check's has it when the player has
       the graph on in the game. */
    if (!imguiAutoQualityActive() || frameGraphShown()) {
        imguiFrameGraphItem(bench3dRunGraph(), window);
    }
#endif
    ImGui::End();
}

extern "C" void imguiBench3dShellFrame(SDL_Window *window,
                                       SDL_Renderer *renderer, bool *close,
                                       bool *quitApp) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        ImGui_ImplSDL3_ProcessEvent(&ev);
        dialogHandleWindowMoveResize(window, &ev);
        /* No B-to-close here: B stops the runs, below. A quit or the
           window's close ends them and closes the dialog. */
        DialogQuitAction qa = dialogQuitClassify(&ev, SDL_GetWindowID(window));
        if (qa != DIALOG_QUIT_NONE) {
            if (close != nullptr) *close = true;
            if (qa == DIALOG_QUIT_APPLICATION && quitApp != nullptr) {
                *quitApp = true;
            }
        }
    }
    if (close != nullptr && *close) {
        bench3dRunStop();
        return;
    }

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    dialogOverrideFramebufferScale(renderer);
    ImGui::NewFrame();
    imguiSteamNavActivateMenuSet();
    imguiSteamNavFeedCurrentContext();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
        sdl3DrawDebugUiKeyHeld(SDL_SCANCODE_ESCAPE)) {
        bench3dRunStop();
    }
    runOverlay(window);
    ImGui::Render();

    int winW = 0, winH = 0;
    SDL_GetWindowSize(window, &winW, &winH);
    SDL_SetRenderDrawColor(renderer, 30, 30, 30, 255);
    SDL_RenderClear(renderer);
    bench3dRunFrame(renderer, winW, winH);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    sdl3DrawDebugFrameDump(); /* the WINBOLO_DEBUG_UI script; nothing without it */
    bench3dRunPresent(renderer);
}

extern "C" void imguiBench3dDialogClosed(void) {
    bench3dPopupForget(&s_popup);
    imguiAutoQualityCancel();
    bench3dRunRelease();
    bench3dRunClearResults();
    s_b.started = false;
    s_b.skins.clear();
    s_b.skinTicked.clear();
    s_b.copied = false;
    s_b.saveFailed = false;
    s_b.savedPath.clear();
}
